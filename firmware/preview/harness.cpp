// Renders every watch screen on the PC using the real firmware UI code.
// The I2C bus is replaced by an SSD1327 RAM simulator, so the PNGs show what
// the panel would actually receive (window commands + nibble packing).
#include <Arduino.h>
#include <Wire.h>
#include <RTClib.h>
#include <vector>
#include "config.h"
#include "display.h"
#include "notifications.h"
#include "phone_data.h"
#include "screen.h"
#include "motion.h"
#include "gfx.h"
#include "timers.h"

uint32_t g_fakeMillis = 1000;
FakeSerial Serial;
TwoWire Wire;
uint8_t g_oledRam[128][64];
RTC_DS3231 rtc;

int displayDimTimeoutMs = DEFAULT_DISPLAY_DIM_TIMEOUT_MS;
int phoneBatteryLevel = 82;
bool phoneCharging = false;
int watchBatteryPct = 76;
bool watchCharging = false;
uint8_t aodMode = 1;
int16_t dndStartMin = -1;
int16_t dndEndMin = -1;
uint32_t stepsToday = 6240;
uint16_t stepGoal = 8000;
uint8_t vibrationPct = 70;
uint8_t brightnessPct = 80;
bool dndEnabled = false;
uint8_t watchfaceStyle = 0;
bool unitsImperial = false;
void nvsPersistAll() {}
void i2cRestart() {}
bool otaActive() { return false; }
uint32_t otaReceived() { return 0; }
uint32_t otaTotal() { return 0; }

// ---- stubs for hardware modules ----
static bool g_connected = true;
bool bleConnected() { return g_connected; }
void bleSendCommand(uint8_t) {}
void bleSendWatchface(uint8_t) {}
void bleSendBattery(uint8_t, bool) {}
bool batterySaverActive() { return false; }
// clock.cpp stand-in: the fake RTC above is the clock
static bool g_clockValid = true;
DateTime clockNow() { return rtc.now(); }
uint32_t clockEpochNow() { return rtc.fakeNow; }
bool clockValid() { return g_clockValid; }
bool clockSetLocal(long long t) { rtc.fakeNow = (uint32_t)t; return true; }
bool clockInDndWindow() { return false; }
uint32_t clockMsToNextSecond() { return 1000; }
uint32_t clockMsToNextMinute() { return 60000; }
void bleSendSteps(uint32_t) {}
void motorPulse() {}
void motorVibrateDuration(uint32_t) {}
void motorVibrateDuration(uint32_t, uint8_t) {}
void motorStartPattern(uint8_t, uint16_t, uint16_t) {}
void resetStepsToday() { stepsToday = 0; }
bool motionCheckForShake() { return false; }
void motionResetIdleTime() {}
uint32_t motionGetIdleTimeMs() { return 0; }
void motionLearnViewPose() {}
void motionCancelWristDown() {}
uint32_t motionStillMs() { return 0; }
void powerWakeWithin(uint32_t) {}
void powerStartUsbMode() {}

// ---- SSD1327 simulator ----
static uint8_t txAddr; static std::vector<uint8_t> txBuf;
static int c0 = 0, c1 = 63, r0 = 0, r1 = 127, cc = 0, cr = 0;
void TwoWire::beginTransmission(uint8_t a) { txAddr = a; txBuf.clear(); }
size_t TwoWire::write(uint8_t b) { txBuf.push_back(b); return 1; }
size_t TwoWire::write(const uint8_t *d, size_t n) { txBuf.insert(txBuf.end(), d, d + n); return n; }
uint8_t TwoWire::endTransmission(bool) {
  if (txAddr != 0x3C || txBuf.empty()) return 0;
  if (txBuf[0] == 0x00) {
    for (size_t i = 1; i < txBuf.size();) {
      uint8_t c = txBuf[i++];
      if ((c == 0x15 || c == 0x75) && i + 2 <= txBuf.size()) {
        uint8_t a = txBuf[i], b = txBuf[i + 1]; i += 2;
        if (c == 0x15) { c0 = a; c1 = b; cc = a; } else { r0 = a; r1 = b; cr = a; }
      }
    }
  } else if (txBuf[0] == 0x40) {
    for (size_t i = 1; i < txBuf.size(); i++) {
      g_oledRam[cr & 127][cc & 63] = txBuf[i];
      if (++cc > c1) { cc = c0; if (++cr > r1) cr = r0; }
    }
  }
  return 0;
}

static void dump(const char *name) {
  char path[128];
  snprintf(path, sizeof(path), "out/%s.raw", name);
  FILE *f = fopen(path, "wb");
  for (int y = 0; y < 96; y++)
    for (int b = 0; b < 64; b++) {
      uint8_t v = g_oledRam[y][b];
      fputc(v >> 4, f); fputc(v & 15, f);
    }
  fclose(f);
}

static void render(const char *name) {
  markScreenDirty();
  renderCurrentScreen();
  dump(name);
}

static void advance(uint32_t ms) { g_fakeMillis += ms; rtc.fakeNow += ms / 1000; }

int main() {
  rtc.fakeNow = DateTime(2026, 10, 17, 10, 42, 37).unixtime();  // Fri
  displaySetup();
  printf("grayscale=%d\n", (int)gfxIsGrayscale());
  wakeDisplay();

  currentPage = PAGE_ALERTS;  render("15_alerts_empty");
  currentPage = PAGE_WEATHER; render("14_weather_empty");
  currentPage = PAGE_MUSIC;   render("16_music_none");

  WeatherData w;
  w.valid = true; w.tempC = 31; w.icon = WX_PARTLY; w.isDay = true;
  w.hiC = 33; w.loC = 24; w.humidity = 62;
  strcpy(w.cond, "Partly cloudy"); strcpy(w.place, "Hyderabad");
  weatherSet(w);
  advance(5 * 60000);

  notifPush("Gmail", "Your Swiggy order receipt - Thanks for ordering!");
  notifPush("Messages", "OTP 482913 is your login code. Do not share.");
  notifPush("WhatsApp", "Mom: Did you eat? Call me when you are free, also bring milk on the way home");

  mediaKnown = true; mediaIsPlaying = true;
  strcpy(mediaTitle, "Kesariya (From Brahmastra)"); strcpy(mediaArtist, "Arijit Singh, Pritam");

  const char *faces[4] = {"01_clock_digital", "02_clock_minimal", "03_clock_classic", "04_clock_bold"};
  currentPage = PAGE_CLOCK;
  for (int i = 0; i < 4; i++) { watchfaceStyle = i; render(faces[i]); }
  watchfaceStyle = 0;

  currentPage = PAGE_ALERTS;  render("05_alerts");
  currentPage = PAGE_WEATHER; render("06_weather");
  currentPage = PAGE_STEPS;   render("07_steps");
  currentPage = PAGE_MUSIC;   render("08_music");
  currentPage = PAGE_CAMERA;  camState = CAM_READY; render("09_camera");
  camState = CAM_NEED_USER;   render("10_camera_needuser");
  currentPage = PAGE_FIND;    phoneRinging = true;
  for (int i = 0; i < 3; i++) { advance(400); screenTick(); }
  render("11_find_ringing");
  phoneRinging = false;       render("12_find");

  currentPage = PAGE_STEPS;
  handleButtonPress(BUTTON_TOP_HOLD);  // arm reset
  render("13_steps_reset_armed");
  advance(4000); screenTick();

  currentPage = PAGE_CLOCK;
  notifPush("WhatsApp", "Rahul: Bro are we still on for cricket at 5? Bring the bat");
  screenShowNotification();
  render("17_popup");
  handleButtonPress(BUTTON_BOTTOM_PRESS);  // dismiss

  // Incoming calls: phone, then a long WhatsApp name.
  snprintf(callName, sizeof(callName), "%s", "Mom");
  snprintf(callApp, sizeof(callApp), "%s", "Phone");
  callActive = true; callStartMs = millis();
  screenShowCall();
  for (int i = 0; i < 2; i++) { advance(400); screenTick(); }
  render("26_call");
  snprintf(callName, sizeof(callName), "%s", "Rahul Sharma (College)");
  snprintf(callApp, sizeof(callApp), "%s", "WhatsApp");
  screenShowCall();
  render("27_call_whatsapp");
  callActive = false; screenEndCall();

  screenToast("Classic");
  render("18_toast");
  advance(2000); screenTick();

  unitsImperial = true; currentPage = PAGE_WEATHER; render("19_weather_imperial"); unitsImperial = false;
  g_connected = false; currentPage = PAGE_CLOCK; render("20_clock_disconnected"); g_connected = true;
  g_clockValid = false; render("25_clock_unsynced"); g_clockValid = true;

  // Agenda: one event on now, one later.
  {
    const uint32_t now = rtc.fakeNow;
    agenda[0] = {now - 600, now + 1200, false, "Design review", "Room 4B"};
    agenda[1] = {now + 5400, now + 9000, false, "Gym with Rahul", ""};
    agendaCount = 2; agendaKnown = true;
    currentPage = PAGE_AGENDA; render("31_agenda");
  }
  // Timer 1:05 into 5 min; stopwatch at 1:23.4.
  currentPage = PAGE_TIMER; render("32_timer_idle");
  timerStartPause(); advance(65000); timersTick(); render("33_timer_running");
  timerCancel();
  currentPage = PAGE_STOPWATCH; stopwatchStartStop(); advance(83400); render("34_stopwatch");
  stopwatchStartStop(); stopwatchReset();
  // Directions on the clock page.
  currentPage = PAGE_CLOCK;
  navActive = true;
  snprintf(navDist, sizeof(navDist), "%s", "250 m");
  snprintf(navText, sizeof(navText), "%s", "Turn left onto MG Road");
  snprintf(navEta, sizeof(navEta), "%s", "12 min \xC2\xB7 4.2 km \xC2\xB7 11:02");
  navTurn = navTurnFromText(navText); navUpdatedMs = millis();
  render("35_nav");
  snprintf(navText, sizeof(navText), "%s", "At the roundabout, take the 2nd exit onto Ring Rd");
  navTurn = navTurnFromText(navText); render("36_nav_roundabout");
  navActive = false;
  // Alerts.
  screenShowAlert(ALERT_TIMER, "Time's up", "5 min timer"); render("37_alert_timer");
  handleButtonPress(BUTTON_TOP_PRESS);
  screenShowAlert(ALERT_MOVE, "Time to move", "a short walk?"); render("38_alert_move");
  handleButtonPress(BUTTON_TOP_PRESS);
  currentPage = PAGE_CLOCK;

  // Watch charging, phone low.
  watchCharging = true; phoneBatteryLevel = 12;
  render("22_clock_charging_lowphone");
  watchfaceStyle = 2; render("23_classic_charging"); watchfaceStyle = 0;
  watchCharging = false; phoneBatteryLevel = 82; phoneCharging = true;

  // AOD: unread apps + music, then steps.
  notifPush("Gmail", "New sign-in on your account");
  notifPush("WhatsApp", "Rahul: Reached?");
  advance(60000);
  tickDisplayDim();  // → AOD
  render("21_aod");
  mediaIsPlaying = false; phoneCharging = false;
  render("24_aod_steps");
  // Each face has its own AOD.
  watchfaceStyle = 1; markScreenDirty(); render("28_aod_minimal");
  watchfaceStyle = 2; markScreenDirty(); render("29_aod_classic");
  watchfaceStyle = 3; markScreenDirty(); render("30_aod_bold");
  watchfaceStyle = 0;
  navActive = true; navUpdatedMs = millis(); markScreenDirty(); render("39_aod_nav"); navActive = false;
  printf("done\n");
  return 0;
}
