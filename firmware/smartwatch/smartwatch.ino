// =============================================================================
// smartwatch.ino — DIY Smartwatch main sketch
// Target: Seeed XIAO ESP32C3
// =============================================================================
//
// Hardware:
//   OLED 128x96 SSD1327 at I2C 0x3C (SDA=D4/GPIO6, SCL=D5/GPIO7), 16 grays
//   MPU6050 at I2C 0x68 (AD0 unconnected), motion INT at D3/GPIO5
//   DS3231 RTC at I2C 0x68 — optional (the phone keeps time, see clock.h);
//     with one fitted, tie the MPU's AD0 to 3.3V to move it to 0x69
//   Buttons at D10/GPIO10 (top) and D0/GPIO2 (bottom), INPUT_PULLUP, active LOW
//   Motor driver at D7/GPIO20
//   Battery ADC at D1/GPIO3 (optional, see config.h)
//
// The phone is the source of time and weather: the companion app pushes them
// over BLE on connect and on a schedule (see protocol_parse.h). The watch has
// no WiFi code, which saves power and removes the WiFi/BLE coexistence issues.
//
// Software architecture: event-driven loop. Nothing polls: every module asks
// for its next turn (powerWakeWithin) and loop() sleeps in powerIdle() until
// then, or until a button, the motion interrupt or a phone message wakes it.
// With the PlatformIO build the chip light-sleeps in between, and deep-sleeps
// when the watch isn't worn (power.h, docs/POWER.md). The BLE task only
// queues incoming messages; everything that touches the display, flash or
// screen state runs here in loop().
//
// Build: PlatformIO, env:xiao (firmware/platformio.ini) — that build is the one
// with light sleep. Libraries: NimBLE-Arduino 2.x, RTClib, U8g2.
// =============================================================================

#include "clock.h"
#include <Wire.h>
#include <Preferences.h>
#include "driver/gpio.h"
#include "esp_system.h"

#include "battery.h"
#include "brightness.h"
#include "ble_notify.h"
#include "button.h"
#include "config.h"
#include "display.h"
#include "epd_bitmap_.h"
#include "gfx.h"
#include "motion.h"
#include "motor.h"
#include "phone_data.h"
#include "power.h"
#include "screen.h"
#include "timers.h"
#include "ota.h"

// =============================================================================
// Global objects
// =============================================================================

// Dynamic configuration variables (externed in config.h)
int      displayDimTimeoutMs = DEFAULT_DISPLAY_DIM_TIMEOUT_MS;
int      phoneBatteryLevel   = -1;
bool     phoneCharging       = false;
int      watchBatteryPct     = -1;          // -1 if ADC not wired, else 0..100
bool     watchCharging       = false;
uint8_t  aodMode             = DEFAULT_AOD_MODE;
int16_t  dndStartMin         = -1;
int16_t  dndEndMin           = -1;
uint32_t stepsToday          = 0;           // reset at midnight
uint16_t stepGoal            = DEFAULT_STEP_GOAL;
uint8_t  vibrationPct        = DEFAULT_VIBRATION_PCT;
uint8_t  brightnessPct       = DEFAULT_BRIGHTNESS_PCT;
bool     dndEnabled          = (DEFAULT_DND_ENABLED != 0);
uint8_t  watchfaceStyle      = WATCHFACE_DIGITAL;
bool     unitsImperial       = (DEFAULT_UNITS_IMPERIAL != 0);

// =============================================================================
// NVS Preferences — persist user settings + step counter across reboots
// =============================================================================
// Called from loop() context only: CONFIG sync, watchface change, every 50
// steps, step resets and before deep sleep.

static Preferences prefs;

void nvsPersistAll() {
  if (!prefs.begin(NVS_NAMESPACE, false)) {   // false = read-write
    Serial.println("[NVS] ERROR: begin() failed for persist");
    return;
  }
  prefs.putUChar("vib_pct",    vibrationPct);
  prefs.putUChar("bright_pct", brightnessPct);
  prefs.putUChar("dnd_en",     dndEnabled ? (uint8_t)1 : (uint8_t)0);
  prefs.putUChar("units_imp",  unitsImperial ? (uint8_t)1 : (uint8_t)0);
  prefs.putUChar("watchface",  watchfaceStyle);
  prefs.putUShort("step_goal", stepGoal);
  prefs.putULong("dim_ms",     (uint32_t)displayDimTimeoutMs);
  prefs.putUChar("aod_mode",   aodMode);
  prefs.putShort("dnd_start",  dndStartMin);
  prefs.putShort("dnd_end",    dndEndMin);

  // Raise to wake: the learned viewing position.
  int16_t view[3];
  if (motionGetViewPose(view)) prefs.putBytes("view_pose", view, sizeof(view));

  // Day tag so the step count is only restored on the same day after reboot.
  int dayTag = motionDayTag();
  if (dayTag > 0) prefs.putUShort("last_doy", (uint16_t)dayTag);
  prefs.putULong("steps_today", stepsToday);
  prefs.end();
}

static void nvsLoadAll() {
  if (!prefs.begin(NVS_NAMESPACE, true)) {    // true = read-only
    Serial.println("[NVS] No existing keys (fresh boot) — using defaults");
    prefs.end();
    return;
  }
  vibrationPct   = prefs.getUChar("vib_pct",    DEFAULT_VIBRATION_PCT);
  brightnessPct  = prefs.getUChar("bright_pct", DEFAULT_BRIGHTNESS_PCT);
  dndEnabled     = (prefs.getUChar("dnd_en",    DEFAULT_DND_ENABLED) != 0);
  unitsImperial  = (prefs.getUChar("units_imp", DEFAULT_UNITS_IMPERIAL) != 0);
  watchfaceStyle = prefs.getUChar("watchface",  WATCHFACE_DIGITAL);
  if (watchfaceStyle >= WATCHFACE_COUNT) watchfaceStyle = WATCHFACE_DIGITAL;
  stepGoal       = prefs.getUShort("step_goal", DEFAULT_STEP_GOAL);
  displayDimTimeoutMs = (int)prefs.getULong("dim_ms", DEFAULT_DISPLAY_DIM_TIMEOUT_MS);
  aodMode        = prefs.getUChar("aod_mode",   DEFAULT_AOD_MODE);
  dndStartMin    = prefs.getShort("dnd_start",  -1);
  dndEndMin      = prefs.getShort("dnd_end",    -1);

  int16_t view[3];
  if (prefs.isKey("view_pose") && prefs.getBytesLength("view_pose") == sizeof(view)) {
    prefs.getBytes("view_pose", view, sizeof(view));
    motionSetViewPose(view);
  }

  // Restore today's steps. Without a DS3231 the date is unknown at boot, so the
  // saved count is kept provisionally and motionClockChanged() resets it once
  // the phone's clock shows it's actually a new day.
  uint16_t savedDoy = prefs.getUShort("last_doy", 0);
  uint32_t savedSteps = prefs.getULong("steps_today", 0UL);
  if (clockValid()) {
    DateTime now = clockNow();
    uint16_t todayTag = (uint16_t)(now.month() * 100 + now.day());
    stepsToday = (savedDoy != 0 && savedDoy == todayTag) ? savedSteps : 0;
    motionSetDayTag(todayTag);
  } else {
    stepsToday = savedDoy ? savedSteps : 0;
    motionSetDayTag(savedDoy ? (int)savedDoy : -1);
  }
  prefs.end();

  Serial.printf("[NVS] Loaded: vib=%u bright=%u dnd=%u units=%u wf=%u goal=%u steps=%lu\n",
                (unsigned)vibrationPct, (unsigned)brightnessPct, (unsigned)dndEnabled,
                (unsigned)unitsImperial, (unsigned)watchfaceStyle, (unsigned)stepGoal,
                (unsigned long)stepsToday);
  applyBrightness();
}

// Real transfers, not just an address ACK: an SSD1327 NOP command and the
// MPU's WHO_AM_I. Chips that answer their address but fail these point at a
// stuck I2C driver (see i2cRestart()), a power problem, or a bus too slow for
// 400 kHz.
static bool oledNop() {
  Wire.beginTransmission(OLED_ADDR);
  Wire.write((uint8_t)0x00);  // command stream
  Wire.write((uint8_t)0xE3);  // NOP
  return Wire.endTransmission() == 0;
}

static int mpuWhoAmI(uint8_t addr) {  // -1 if the read fails
  Wire.beginTransmission(addr);
  Wire.write((uint8_t)0x75);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(addr, (uint8_t)1) != 1) return -1;
  return Wire.read();
}

// Log every device answering on the I2C bus (expect 0x3C OLED, 0x68 MPU6050;
// with a DS3231 that's 0x68 and the MPU at 0x69). Makes a missing or
// mis-addressed chip obvious at boot.
// Scans at 100 kHz, which still works on a bus with weak pull-ups.
static void logI2cDevices(bool levels) {
  if (levels) {
    // Before the scan: changing the bus clock also rebuilds the driver's
    // per-device state, which would hide a stuck driver.
    const int who = mpuWhoAmI(MPU6050_ADDR);
    char mpu[8];
    snprintf(mpu, sizeof(mpu), who < 0 ? "FAIL" : "0x%02X", who);
    Serial.printf("[I2C] Transfers: display %s, MPU 0x%02X WHO_AM_I %s\n",
                  oledNop() ? "ok" : "FAIL", MPU6050_ADDR, mpu);
  }
  char found[64] = {0};
  size_t len = 0;
  Wire.setClock(100000);
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0 && len + 6 < sizeof(found))
      len += snprintf(found + len, sizeof(found) - len, " 0x%02X", addr);
  }
  Wire.setClock(OLED_I2C_HZ);
  Serial.printf("[I2C] Devices:%s\n", len ? found : " none");
  if (levels || !len) {
    // A line held low means a module on the bus has no power (its protection
    // diodes clamp SDA/SCL) or a short. Both high: check wiring and pull-ups
    // (the GY-521 MPU board carries the bus's 4.7k pull-ups).
    Serial.printf("[I2C] Line levels: SDA=%d SCL=%d (both should be 1 when idle)\n",
                  gpio_get_level((gpio_num_t)SDA), gpio_get_level((gpio_num_t)SCL));
  }
}

void i2cDiagnostics() { logI2cDevices(true); }

// Seen on the bench (2026-10-20): the ESP32's I2C driver got into a state where
// every transfer failed with ESP_ERR_INVALID_STATE, although the chips answered
// their addresses and both lines idled high. Rebuilding the driver's state
// fixed it every time; the trigger wasn't found. So the display and motion
// code restart the driver when they see that pattern.
void i2cRestart() {
  Wire.end();
  Wire.begin();
  Wire.setClock(OLED_I2C_HZ);
  Serial.println("[I2C] Chips answer but transfers fail - restarted the I2C driver");
}

// =============================================================================
// setup()
// =============================================================================

void setup() {
  Serial.begin(115200);
  // On battery there's no USB host: never let a log line block the loop.
  Serial.setTxTimeoutMs(0);
  // Cold boot with a computer attached: give a serial monitor a few seconds
  // to reopen the port (the computer re-enumerates it after every reset), so
  // the boot log isn't lost. On battery or a charger this costs at most 1 s.
  if (esp_reset_reason() != ESP_RST_DEEPSLEEP) {
    while (!batteryUsbHostPresent() && millis() < 1000) delay(10);
    if (batteryUsbHostPresent()) {
      while (!Serial && millis() < 8000) delay(10);
    }
  }

  // Power first: wake cause, light sleep, the GPIO interrupt service.
  powerSetup();
  const bool resumed = powerWokeFromDeepSleep();  // straight back to the clock
  Serial.printf("=== DIY Smartwatch %s (CPU %lu MHz, reset: %s) ===\n",
                resumed ? "waking up" : "booting", (unsigned long)getCpuFrequencyMhz(),
                powerResetReasonName());

  // ---- I2C ----------------------------------------------------------------
  Wire.begin();  // default SDA/SCL (D4=GPIO6, D5=GPIO7 on XIAO ESP32C3)
  Wire.setClock(OLED_I2C_HZ);
  if (!resumed) logI2cDevices(false);

  // ---- Clock (phone-synced; a DS3231, if present, is used as backup) -------
  // After deep sleep the system time is still running, so the clock is valid.
  clockSetup();

  // ---- OLED + splash ------------------------------------------------------
  displaySetup();
  if (!resumed) {
    displayClear();
    gfxLayer(GRAY_HI, [] { u8g2.drawXBM(0, 0, 128, 96, epd_bitmap_owl3); });
    displayFlush();
  }

  // ---- IO -----------------------------------------------------------------
  motorSetup();
  buttonSetup();
  motionSetup();

  nvsLoadAll();
  brightnessSetup();
  timersSetup();
  weatherRestore();  // kept in RTC memory through deep sleep

  // ---- BLE (phone pushes time + weather once it connects) -----------------
  bleSetup();
  batterySetup();  // after BLE so the first reading can be reported

  markScreenDirty();
  if (resumed && !powerWokeByButton()) {
    // Woken by movement: could be a toss in bed. Raise to wake (or a press)
    // decides whether the screen lights up.
    displaySleepNow();
  } else {
    wakeDisplay();
  }
  if (!resumed) motorPulse();  // boot confirmation buzz
  Serial.println("=== Boot complete ===");
}

// =============================================================================
// loop() — event driven; every task schedules its own next turn
// =============================================================================

void loop() {
  tickMotor();

  // Phone messages first so a fresh notification is drawn this pass.
  bleProcessIncoming();
  bleTick();

  ButtonEvent btn;
  while ((btn = buttonTick()) != BUTTON_NONE) handleButtonPress(btn);

  motionTick();
  if (stepGoalJustHit()) {
    Serial.println("[Goal] Step goal hit!");
    wakeDisplay();
    screenToast("Step goal reached!");
    motorStartPattern(3, 300, 150);
  }

  timersTick();           // timer end, move reminder
  tickDisplayDim();       // before rendering, so a dim/AOD change is drawn now
  screenTick();
  renderCurrentScreen();  // no-op unless something changed

  // Poll again right after a frame push so a press made during it is
  // handled without waiting another loop.
  while ((btn = buttonTick()) != BUTTON_NONE) handleButtonPress(btn);

  batteryTick();
  otaTick();    // reboots into new firmware once an update is in
  otaConfirmBootHealth(displayHealthy() && motionHealthy());
  powerTick();  // may not return: deep sleep when the watch isn't worn

  // Something changed after this pass's render: draw it right away.
  if (isScreenDirty() && !isDisplayOff()) powerWakeWithin(0);

  // Sleep until the soonest thing any module asked for, or until a button,
  // the motion interrupt or the phone wakes us. The chip light-sleeps here.
  powerIdle();
}
