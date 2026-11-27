#include "power.h"
#include "battery.h"
#include "ble_notify.h"
#include "clock.h"
#include "config.h"
#include "display.h"
#include "motion.h"
#include "motor.h"
#include "timers.h"

#include <Arduino.h>
#include "driver/gpio.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#if CONFIG_PM_ENABLE
#include "esp_pm.h"
#endif

// =============================================================================
// power.cpp — see power.h
// =============================================================================

static TaskHandle_t mainTask = nullptr;
static uint32_t     waitMs = LOOP_MAX_IDLE_MS;  // soonest request this pass
static bool         wokeFromDeepSleep = false;
static bool         wokeByButton = false;
// Woken from deep sleep by movement and nobody has looked at the watch yet
// (no press, no raise): a toss in bed, or a nudge on the table. Sleeps again
// after UNCONFIRMED_SLEEP_MS still instead of the full timeout.
static bool         unconfirmedWake = false;
#define UNCONFIRMED_SLEEP_MS (2UL * 60UL * 1000UL)
static bool         lightSleep = false;
static uint32_t     usbAwakeUntilMs = BOOT_AWAKE_MS;
static uint32_t     usbIgnoreUntilMs = 0;  // bench test: light sleep despite USB
static uint32_t     loopWakes = 0;
static uint32_t     lastStatsMs = 0;
static bool         lockHeld[PWR_LOCK_COUNT] = {};
#if CONFIG_PM_ENABLE
static esp_pm_lock_handle_t locks[PWR_LOCK_COUNT] = {};
#endif

RTC_DATA_ATTR static uint32_t deepSleepCount = 0;  // survives deep sleep

#define STATS_EVERY_MS (30UL * 60UL * 1000UL)

uint32_t powerLoopWakes() { return loopWakes; }
bool powerWokeFromDeepSleep() { return wokeFromDeepSleep; }
bool powerWokeByButton() { return wokeByButton; }
bool powerLightSleepEnabled() { return lightSleep; }

void powerSetup() {
  mainTask = xTaskGetCurrentTaskHandle();
  wokeFromDeepSleep = (esp_reset_reason() == ESP_RST_DEEPSLEEP);
  if (wokeFromDeepSleep) {
    wokeByButton = (esp_sleep_get_gpio_wakeup_status() & (1ULL << PIN_WAKE_BUTTON)) != 0;
    unconfirmedWake = !wokeByButton;
  }
  // One GPIO interrupt service for the buttons and the motion interrupt
  // (installed here once; a second install only logs an error).
  gpio_install_isr_service(0);

#if CONFIG_PM_ENABLE
  static const char *const names[PWR_LOCK_COUNT] = {"motor", "usb", "ota"};
  for (int i = 0; i < PWR_LOCK_COUNT; i++) {
    // APB_FREQ_MAX also blocks light sleep, and keeps the PLL that the PWM
    // timer and the USB PHY run from.
    esp_pm_lock_create(ESP_PM_APB_FREQ_MAX, 0, names[i], &locks[i]);
  }
  // Awake through boot, so a computer can still reach the USB port.
  powerLock(PWR_LOCK_USB, true);

  esp_pm_config_t cfg = {};
  cfg.max_freq_mhz = CPU_FREQ_MHZ;
  cfg.min_freq_mhz = 40;  // the crystal; the PLL is off below max
  cfg.light_sleep_enable = true;
  esp_err_t err = esp_pm_configure(&cfg);
  if (err == ESP_ERR_NOT_SUPPORTED) {  // PM without tickless idle: scaling only
    cfg.light_sleep_enable = false;
    err = esp_pm_configure(&cfg);
  } else {
    lightSleep = (err == ESP_OK);
  }
  // Buttons and the motion interrupt wake the chip (pins set up by their
  // modules with gpio_wakeup_enable).
  esp_sleep_enable_gpio_wakeup();
  Serial.printf("[Power] PM %s, light sleep %s, CPU %d-%d MHz\n", err == ESP_OK ? "on" : "failed",
                lightSleep ? "ON" : "off", cfg.min_freq_mhz, cfg.max_freq_mhz);
#else
  // Stock Arduino core: no power management compiled in. A fixed lower clock
  // is the only lever left.
  setCpuFrequencyMhz(CPU_FREQ_MHZ);
  Serial.printf("[Power] Stock core: no light sleep (build env:xiao for it), CPU %lu MHz\n",
                (unsigned long)getCpuFrequencyMhz());
#endif

  if (wokeFromDeepSleep)
    Serial.printf("[Power] Woke from deep sleep #%lu (%s)\n", (unsigned long)deepSleepCount,
                  wokeByButton ? "button" : "movement");
}

// ---- loop() scheduling ---------------------------------------------------------------

void powerWakeWithin(uint32_t ms) {
  if (ms < waitMs) waitMs = ms;
}

void powerIdle() {
  uint32_t ms = waitMs;
  waitMs = LOOP_MAX_IDLE_MS;
  loopWakes++;
  if (ms == 0) ms = 1;
  // Returns early when an interrupt or the BLE task calls powerNotify*().
  // While this task and all others wait, the idle task light-sleeps the chip.
  ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms));
}

void powerNotify() {
  if (mainTask) xTaskNotifyGive(mainTask);
}

void IRAM_ATTR powerNotifyFromIsr() {
  if (!mainTask) return;
  BaseType_t woken = pdFALSE;
  vTaskNotifyGiveFromISR(mainTask, &woken);
  if (woken) portYIELD_FROM_ISR();
}

// ---- Locks -------------------------------------------------------------------------------

void powerLock(PowerLock lock, bool hold) {
  if (lock >= PWR_LOCK_COUNT || lockHeld[lock] == hold) return;
  lockHeld[lock] = hold;
#if CONFIG_PM_ENABLE
  if (!locks[lock]) return;
  if (hold) esp_pm_lock_acquire(locks[lock]);
  else      esp_pm_lock_release(locks[lock]);
#endif
}

void powerUsbStayAwake(uint32_t ms) {
  uint32_t until = millis() + ms;
  if ((int32_t)(until - usbAwakeUntilMs) > 0) usbAwakeUntilMs = until;
  powerNotify();
}

void powerStartUsbMode() {
  Serial.println("[Power] USB mode: no light sleep for 10 min");
  powerUsbStayAwake(USB_MODE_MS);
}

// ---- Deep sleep --------------------------------------------------------------------------

static bool deepSleepDue(bool &night) {
  night = false;
  if (!isDisplayAsleep()) unconfirmedWake = false;  // someone looked: a real wake
  if (!isDisplayAsleep() || motorBusy() || watchCharging || lockHeld[PWR_LOCK_USB]) return false;
  if (timersBusy()) return false;  // deep sleep would lose the stopwatch / timer
  uint32_t still = motionStillMs();  // 0 when there's no MPU to wake us again
  if (still >= OFFWRIST_SLEEP_MS) return true;
  if (unconfirmedWake && still >= UNCONFIRMED_SLEEP_MS) return true;
  night = clockInDndWindow();
  return night && still >= NIGHT_SLEEP_MS;
}

static void enterDeepSleep(bool night) {
  deepSleepCount++;
  Serial.printf("[Power] Not worn (%s) — deep sleep #%lu. Bottom button or movement wakes.\n",
                night ? "still at night" : "still", (unsigned long)deepSleepCount);
  powerPrintStats();

  nvsPersistAll();        // steps; notifications/weather sit in RTC memory
  timersPersist();
  bleShutdown();          // tell the phone now instead of after a 6 s timeout
  displayPowerOff();
  motorPrepareDeepSleep();
  bool motionWake = motionPrepareDeepSleep();

  esp_deep_sleep_enable_gpio_wakeup(1ULL << PIN_WAKE_BUTTON, ESP_GPIO_WAKEUP_GPIO_LOW);
  if (motionWake) esp_deep_sleep_enable_gpio_wakeup(1ULL << PIN_MOTION_INT, ESP_GPIO_WAKEUP_GPIO_HIGH);
  delay(20);  // let the last log line out
  esp_deep_sleep_start();
}

void powerSleepTest(uint32_t ms) {
  Serial.printf("[Power] Sleep test: light sleep allowed for %lus despite USB — serial drops until then\n",
                (unsigned long)(ms / 1000));
  Serial.flush();
  usbIgnoreUntilMs = millis() + ms;
  usbAwakeUntilMs = millis();
  powerNotify();
}

void powerDeepSleepNow() {
  enterDeepSleep(false);
}

void powerTick() {
  const uint32_t now = millis();

  // Bench test ('z'): ignore the computer for a while so the chip can light-
  // sleep, then stay awake so the USB port comes back.
  const bool testing = (int32_t)(usbIgnoreUntilMs - now) > 0;
  if (testing) {
    powerWakeWithin(usbIgnoreUntilMs - now);
  } else if (usbIgnoreUntilMs) {
    usbIgnoreUntilMs = 0;
    powerUsbStayAwake(30000);
    Serial.println("[Power] Sleep test over: awake for USB");
  }

  // USB serial needs the chip awake: while a computer is attached, right
  // after boot, after a possible plug-in, and in USB mode. A wall charger
  // doesn't need USB serial; a voltage trend cannot prove external power.
  // isPlugged() reads "gone" for a moment now and then (the core's SOF
  // watchdog). With the battery reading also saying "charging" that never
  // mattered; without it, one such glitch dropped the lock, the chip
  // light-slept, USB died with it and the computer lost the watch until a
  // reset. Only a host missing USB_HOST_GONE_MS in a row counts as gone.
  static bool hostSeen = false;
  static uint32_t hostSeenMs = 0;
  static bool hostGoneLogged = false;
  if (!testing && batteryUsbHostPresent()) {
    if (hostSeen && now - hostSeenMs >= 500)
      Serial.printf("[Power] USB frames back after %lu ms\n", (unsigned long)(now - hostSeenMs));
    hostSeen = true;
    hostSeenMs = now;
    hostGoneLogged = false;
  }
  const bool host = !testing && hostSeen && now - hostSeenMs < USB_HOST_GONE_MS;
  // A rising LiPo voltage can also be recovery after an OLED/radio load. The
  // charging estimate is for the UI; it must never hold an awake lock.
  const bool window = !testing && (int32_t)(usbAwakeUntilMs - now) > 0;
  if (hostSeen && !host && !hostGoneLogged) {
    hostGoneLogged = true;
    Serial.printf("[Power] No USB frames for %lu s (unplugged, or the computer suspended the "
                  "port)%s\n", (unsigned long)(USB_HOST_GONE_MS / 1000),
                  window ? "" : " - light sleep allowed");
  }
  powerLock(PWR_LOCK_USB, host || window);
  if (host) powerWakeWithin(20);  // serial shortcuts (buttonTick) stay responsive
  else if (!testing && (int32_t)(usbAwakeUntilMs - now) > 0) powerWakeWithin(usbAwakeUntilMs - now);

  if (now - lastStatsMs >= STATS_EVERY_MS) {
    lastStatsMs = now;
    powerPrintStats();
  }

  bool night = false;
  if (deepSleepDue(night)) enterDeepSleep(night);
}

const char *powerResetReasonName() {
  static const char *const names[] = {
      "unknown", "power on", "RESET pin", "software", "crash", "interrupt watchdog",
      "task watchdog", "watchdog", "deep sleep", "brownout", "SDIO", "USB", "JTAG",
      "eFuse", "power glitch", "CPU lockup"};
  const esp_reset_reason_t r = esp_reset_reason();
  return (size_t)r < sizeof(names) / sizeof(names[0]) ? names[r] : "other";
}

void powerPrintStats() {
  uint32_t st[4];
  displayGetStateMs(st);
  Serial.printf("[Power] up %lus (reset: %s) | screen bright %lus dim %lus aod %lus off %lus | "
                "loop wakes %lu | battery %d mV | light sleep %s | deep sleeps %lu\n",
                (unsigned long)(millis() / 1000), powerResetReasonName(),
                (unsigned long)(st[0] / 1000), (unsigned long)(st[1] / 1000),
                (unsigned long)(st[2] / 1000), (unsigned long)(st[3] / 1000),
                (unsigned long)loopWakes, batteryMillivolts(), lightSleep ? "on" : "off",
                (unsigned long)deepSleepCount);
  Serial.printf("[Power] renders %lu | locks motor=%d usb=%d ota=%d | charge estimate=%d (not a sleep lock)\n",
                (unsigned long)displayRenderCount(), lockHeld[PWR_LOCK_MOTOR],
                lockHeld[PWR_LOCK_USB], lockHeld[PWR_LOCK_OTA], watchCharging);
}
