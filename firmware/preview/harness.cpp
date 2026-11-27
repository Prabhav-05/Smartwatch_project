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
#include "games.h"
#include "oled_policy.h"
#include "brightness.h"
#include "game_logic.h"
#include <cassert>

uint32_t g_fakeMillis = 1000;
FakeSerial Serial;
TwoWire Wire;
uint8_t g_oledRam[128][64];
uint8_t g_displayContrast = 0;
uint32_t g_displayCommandMs = 0;
static bool g_oledInverted = false;
static uint32_t g_physicalIdle = 0, g_nextWake = UINT32_MAX;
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
static bool updating = false;
bool otaActive() { return updating; }
uint32_t otaReceived() { return 0; }
uint32_t otaTotal() { return 0; }

// ---- stubs for hardware modules ----
static bool g_connected = true;
bool bleConnected() { return g_connected; }
bool bleConnectedMac() { return false; }
bool bleConnectedAny() { return g_connected; }
void bleOpenPairingWindow() {}
void bleSendCommand(uint8_t) {}
void bleSendWatchface(uint8_t) {}
static int g_brightnessReports = 0;
static uint32_t g_buttonHoldToken = 0;
uint32_t buttonHoldToken() { return g_buttonHoldToken; }
void bleSendBrightness() { ++g_brightnessReports; }
static uint8_t g_agendaDay = 255;
static uint16_t g_agendaCursor = 0;
static uint32_t g_agendaIdentity = 0;
static bool g_agendaFetch = false;
void bleRequestAgenda(uint8_t day, uint16_t cursor, uint32_t identity, uint32_t, bool fetch) {
  g_agendaDay = day; g_agendaCursor = cursor; g_agendaIdentity = identity; g_agendaFetch = fetch;
}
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
void motorStop() {}
void motorVibrateDuration(uint32_t) {}
void motorVibrateDuration(uint32_t, uint8_t) {}
void motorStartPattern(uint8_t, uint16_t, uint16_t) {}
void resetStepsToday() { stepsToday = 0; }
bool motionCheckForShake() { return false; }
void motionResetIdleTime() {}
uint32_t motionGetIdleTimeMs() { return g_physicalIdle; }
void motionLearnViewPose() {}
void motionCancelWristDown() {}
void motionSetGameMode(bool) {}
static int16_t g_tiltX = 0, g_tiltY = 0;
bool motionGameSample(int16_t &x, int16_t &y) { x = g_tiltX; y = g_tiltY; return true; }
bool motionHealthy() { return true; }
uint32_t motionStillMs() { return 0; }
void powerWakeWithin(uint32_t ms) { if (ms < g_nextWake) g_nextWake = ms; }
void powerStartUsbMode() {}

// ---- SSD1327 simulator ----
static uint8_t txAddr; static std::vector<uint8_t> txBuf;
static bool g_failDataWrites = false;
static int g_failedDataWrites = 0;
static int c0 = 0, c1 = 63, r0 = 0, r1 = 127, cc = 0, cr = 0;
void TwoWire::beginTransmission(uint8_t a) { txAddr = a; txBuf.clear(); }
size_t TwoWire::write(uint8_t b) { txBuf.push_back(b); return 1; }
size_t TwoWire::write(const uint8_t *d, size_t n) { txBuf.insert(txBuf.end(), d, d + n); return n; }
uint8_t TwoWire::endTransmission(bool) {
  if (txAddr != 0x3C || txBuf.empty()) return 0;
  if (g_failDataWrites && txBuf[0] == 0x40) { ++g_failedDataWrites; return 4; }
  if (txBuf[0] == 0x00) {
    for (size_t i = 1; i < txBuf.size();) {
      uint8_t c = txBuf[i++];
      if (c == 0xA7) g_oledInverted = true;
      if (c == 0xA4) g_oledInverted = false;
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
  markScreenDirty(true); // explicit snapshot, including AOD face variants
  renderCurrentScreen();
  dump(name);
}

static void advance(uint32_t ms) { g_fakeMillis += ms; rtc.fakeNow += ms / 1000; }

// Steer the real UI using only its rendered ball position and fake sensor
// input. This exercises completion/level transitions without test-only hooks
// into the game controller's private state.
static void solveVisibleMaze(uint8_t level) {
  arcade::Maze course; course.reset(level);
  const int size = arcade::Maze::W * arcade::Maze::H;
  int parent[size], queue[size], head = 0, tail = 0;
  for (auto &p : parent) p = -1;
  const int start = course.start.y * arcade::Maze::W + course.start.x;
  const int goal = course.goal.y * arcade::Maze::W + course.goal.x;
  parent[start] = start; queue[tail++] = start;
  const int dx[] = {1, 0, -1, 0}, dy[] = {0, 1, 0, -1};
  while (head < tail) {
    int cell = queue[head++], x = cell % arcade::Maze::W, y = cell / arcade::Maze::W;
    for (int d = 0; d < 4; ++d) {
      int nx = x + dx[d], ny = y + dy[d], next = ny * arcade::Maze::W + nx;
      if (nx < 0 || nx >= arcade::Maze::W || ny < 0 || ny >= arcade::Maze::H || course.walls[ny][nx] || parent[next] >= 0) continue;
      parent[next] = cell; queue[tail++] = next;
    }
  }
  assert(parent[goal] >= 0);
  int route[size], count = 0;
  for (int cell = goal; cell != start; cell = parent[cell]) route[count++] = cell;
  bool cleared = false;
  for (int i = count - 1; i >= 0 && !cleared; --i) {
    const int targetX = route[i] % arcade::Maze::W * 8 + 4;
    const int targetY = route[i] / arcade::Maze::W * 8 + 4;
    for (int frame = 0; frame < 150; ++frame) {
      markScreenDirty(); renderCurrentScreen();
      int sumX = 0, sumY = 0, pixels = 0;
      for (int y = 16; y < 88; ++y) for (int x = 4; x < 124; ++x) {
        uint8_t packed = g_oledRam[y][x / 2];
        if (((x & 1) ? packed & 15 : packed >> 4) == GRAY_HI) { sumX += x - 4; sumY += y - 16; ++pixels; }
      }
      assert(pixels > 0);
      float ex = targetX - float(sumX) / pixels, ey = targetY - float(sumY) / pixels;
      if (fabsf(ex) < 1 && fabsf(ey) < 1) break;
      g_tiltX = fabsf(ex) < 1 ? 0 : (int16_t)fmaxf(-400, fminf(400, ex * 70));
      g_tiltY = fabsf(ey) < 1 ? 0 : (int16_t)fmaxf(-400, fminf(400, ey * 70));
      advance(40); screenTick();
      if (!gamesIsPlaying()) { assert(i == 0); cleared = true; break; }
    }
  }
  g_tiltX = g_tiltY = 0;
  assert(cleared);
}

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
  // Arcade: real input routing, gameplay, pause and interruption handling.
  wakeDisplay();
  currentPage = PAGE_GAMES; render("40_games");
  handleButtonPress(BUTTON_TOP_HOLD); render("41_game_menu");
  handleButtonPress(BUTTON_TOP_HOLD); render("46_maze_ready");
  handleButtonPress(BUTTON_TOP_PRESS); assert(!gamesIsPlaying()); render("47_maze_centering");
  for (int i = 0; i < 18; ++i) { advance(30); screenTick(); }
  assert(gamesIsPlaying()); render("42_maze");
  screenShowNotification(); assert(!gamesIsPlaying());
  handleButtonPress(BUTTON_BOTTOM_PRESS); // dismiss notification, stays paused
  assert(!gamesIsPlaying());
  handleButtonPress(BUTTON_TOP_PRESS);
  for (int i = 0; i < 18; ++i) { advance(30); screenTick(); }
  assert(gamesIsPlaying());
  solveVisibleMaze(0); render("50_maze_cleared");
  assert(!gamesIsPlaying());
  // A notification during the inter-level result must require explicit resume.
  screenShowNotification(); advance(2000); screenTick();
  handleButtonPress(BUTTON_BOTTOM_PRESS); assert(!gamesIsPlaying());
  handleButtonPress(BUTTON_TOP_PRESS);
  for (int i = 0; i < 18; ++i) { advance(30); screenTick(); }
  assert(gamesIsPlaying()); render("51_maze_level2");
  solveVisibleMaze(1);
  advance(1499); screenTick(); assert(!gamesIsPlaying());
  advance(1); screenTick(); assert(gamesIsPlaying()); render("52_maze_level3");
  handleButtonPress(BUTTON_BOTTOM_HOLD);
  handleButtonPress(BUTTON_TOP_HOLD); // choose any course on the instructions
  for (int i = 0; i < 7; ++i) handleButtonPress(BUTTON_BOTTOM_PRESS);
  render("53_maze_level10_ready");
  handleButtonPress(BUTTON_TOP_PRESS);
  for (int i = 0; i < 18; ++i) { advance(30); screenTick(); }
  solveVisibleMaze(9); render("54_maze_all_clear");
  advance(2000); screenTick(); assert(!gamesIsPlaying()); // final level stays finished
  for (ButtonEvent tap : {BUTTON_TOP_PRESS, BUTTON_BOTTOM_PRESS, BUTTON_TOP_DOUBLE}) {
    handleButtonPress(tap); assert(gamesIsOpen() && !gamesIsPlaying());
  }
  handleButtonPress(BUTTON_TOP_HOLD); // final result requires a deliberate retry
  for (int i = 0; i < 18; ++i) { advance(30); screenTick(); }
  assert(gamesIsPlaying()); render("55_maze_restart_level1");
  // A timed-out maze uses the same hold-only result actions as a win.
  for (int i = 0; i < 90 && gamesIsPlaying(); ++i) {
    if (i % 10 == 0) handleButtonPress(BUTTON_BOTTOM_PRESS);
    advance(1000); screenTick();
  }
  assert(!gamesIsPlaying()); render("57_maze_game_over");
  for (ButtonEvent tap : {BUTTON_TOP_PRESS, BUTTON_BOTTOM_PRESS, BUTTON_TOP_DOUBLE}) {
    handleButtonPress(tap); assert(gamesIsOpen() && !gamesIsPlaying());
  }
  handleButtonPress(BUTTON_BOTTOM_HOLD); // game menu
  handleButtonPress(BUTTON_TOP_HOLD); assert(!gamesIsPlaying()); // instructions, not retry
  handleButtonPress(BUTTON_BOTTOM_HOLD); // back to menu
  handleButtonPress(BUTTON_TOP_PRESS); // Snake
  handleButtonPress(BUTTON_TOP_HOLD); // instructions
  handleButtonPress(BUTTON_TOP_PRESS); assert(gamesIsPlaying()); render("43_snake");
  handleButtonPress(BUTTON_TOP_DOUBLE); // rapid top taps turn; must not leave arcade
  assert(currentPage == PAGE_GAMES && gamesIsPlaying());
  handleButtonPress(BUTTON_BOTTOM_HOLD);
  handleButtonPress(BUTTON_TOP_PRESS); // Flappy Bird
  handleButtonPress(BUTTON_TOP_HOLD);
  handleButtonPress(BUTTON_TOP_PRESS); assert(gamesIsPlaying());
  for (int i = 0; i < 48; ++i) { if (i % 12 == 0) handleButtonPress(BUTTON_TOP_PRESS); advance(60); screenTick(); }
  render("44_flappy");
  handleButtonPress(BUTTON_TOP_HOLD); assert(!gamesIsPlaying()); render("45_game_paused");
  handleButtonPress(BUTTON_TOP_PRESS); assert(gamesIsPlaying());
  for (int i = 0; i < 80 && gamesIsPlaying(); ++i) { advance(33); screenTick(); }
  assert(!gamesIsPlaying()); render("56_flappy_game_over");
  for (ButtonEvent tap : {BUTTON_TOP_PRESS, BUTTON_BOTTOM_PRESS, BUTTON_TOP_DOUBLE}) {
    handleButtonPress(tap); assert(gamesIsOpen() && !gamesIsPlaying());
  }
  handleButtonPress(BUTTON_TOP_HOLD); assert(gamesIsPlaying());
  for (int i = 0; i < 80 && gamesIsPlaying(); ++i) { advance(33); screenTick(); }
  assert(!gamesIsPlaying());
  handleButtonPress(BUTTON_BOTTOM_HOLD); // deliberate return to menu
  handleButtonPress(BUTTON_TOP_HOLD); assert(!gamesIsPlaying()); // instructions
  handleButtonPress(BUTTON_BOTTOM_HOLD); // menu
  handleButtonPress(BUTTON_BOTTOM_HOLD); assert(!gamesIsOpen()); // close launcher
  handleButtonPress(BUTTON_BOTTOM_HOLD); assert(currentPage == PAGE_CLOCK);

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

  // Exercise the real renderer: background steps cannot defeat AOD cadence.
  {
    const uint32_t renders = displayRenderCount();
    for (int i = 0; i < 30; ++i) {
      ++stepsToday; markScreenDirty(); renderCurrentScreen();
      assert(!isScreenDirty() && displayRenderCount() == renders);
    }
    advance(60000); renderCurrentScreen();
    assert(displayRenderCount() == renders + 1);
    wakeDisplay(); renderCurrentScreen(); displaySleepNow(); renderCurrentScreen();
    assert(displayRenderCount() == renders + 3); // re-entry within a minute
    markScreenDirty(true); renderCurrentScreen();
    assert(displayRenderCount() == renders + 4); // panel recovery
  }

  // Media transitions update real AOD pixels in the same minute without
  // waking/brightening the display. Repeated state still coalesces.
  {
    watchfaceStyle = WATCHFACE_DIGITAL; navActive = false;
    mediaIsPlaying = false; mediaTitle[0] = 0;
    renderCurrentScreen();
    const uint8_t contrast = displayCurrentContrast();
    uint8_t before[sizeof(g_oledRam)]; memcpy(before, g_oledRam, sizeof(before));
    uint32_t renders = displayRenderCount();
    snprintf(mediaTitle, sizeof(mediaTitle), "First song"); mediaIsPlaying = true;
    markScreenDirty(); renderCurrentScreen();
    assert(displayRenderCount() == ++renders && memcmp(before, g_oledRam, sizeof(before)) != 0);
    assert(isDisplayAOD() && displayCurrentContrast() == contrast);
    memcpy(before, g_oledRam, sizeof(before));
    snprintf(mediaTitle, sizeof(mediaTitle), "Next track");
    markScreenDirty(); renderCurrentScreen();
    assert(displayRenderCount() == ++renders && memcmp(before, g_oledRam, sizeof(before)) != 0);
    for (int i = 0; i < 30; ++i) {
      markScreenDirty(); renderCurrentScreen(); // duplicate MEDIA payloads
      assert(displayRenderCount() == renders && !isScreenDirty());
    }
    memcpy(before, g_oledRam, sizeof(before));
    mediaIsPlaying = false; markScreenDirty(); renderCurrentScreen();
    assert(displayRenderCount() == ++renders && memcmp(before, g_oledRam, sizeof(before)) != 0);
    mediaIsPlaying = true; markScreenDirty(); renderCurrentScreen();
    assert(displayRenderCount() == ++renders);
    mediaIsPlaying = false; mediaTitle[0] = 0; // active source disconnects
    markScreenDirty(); renderCurrentScreen();
    assert(displayRenderCount() == ++renders);
    ++stepsToday; markScreenDirty(); renderCurrentScreen();
    assert(displayRenderCount() == renders && !isScreenDirty());
    assert(isDisplayAOD() && displayCurrentContrast() == contrast);
  }

  // Time to move: dismiss exactly at 45 seconds without needing another event.
  currentPage = PAGE_CLOCK;
  screenShowAlert(ALERT_MOVE, "Time to move", "a short walk?");
  advance(44999); screenTick(); assert(screenWantsLongIdle());
  advance(1); screenTick(); assert(!screenWantsLongIdle());

  // Alerts use sparse brightness-capped pulses, never panel inversion.
  wakeDisplay(); callActive = true; screenShowCall(); tickDisplayDim();
  assert(!g_oledInverted && displayFlashActive());
  screenShowAlert(ALERT_TIMER, "Time's up", "queued timer");
  screenShowAlert(ALERT_MOVE, "Time to move", "queued move");
  screenShowNotification();
  assert(displayFlashOwner() == FLASH_CALL);
  callActive = false; screenEndCall(); assert(!displayFlashActive());
  displayPowerOff(); g_displayCommandMs = 2; // real I2C commands consume time
  screenTick(); assert(displayFlashOwner() == FLASH_TIMER);
  screenEndCall(); assert(displayFlashOwner() == FLASH_TIMER); // stale call end cannot stop timer
  handleButtonPress(BUTTON_TOP_PRESS); displayPowerOff(); screenTick();
  assert(displayFlashOwner() == FLASH_MOVE);
  screenShowNotification(); assert(displayFlashOwner() == FLASH_MOVE);
  handleButtonPress(BUTTON_TOP_PRESS); displayPowerOff(); currentPage = PAGE_CLOCK; screenTick();
  assert(displayFlashOwner() == FLASH_NOTIFICATION);
  handleButtonPress(BUTTON_TOP_PRESS); // dismiss queued notification
  assert(currentPage == PAGE_CLOCK); // popup consumed the press instead of navigating
  assert(!displayFlashActive());
  g_displayCommandMs = 0;
  displayFlashStop();
  for (int i = 0; i < 20; ++i) { advance(150); tickDisplayDim(); assert(!g_oledInverted && !displayFlashActive()); }

  brightnessSettings.automatic = false;
  for (uint8_t percent : {uint8_t(0), uint8_t(1), uint8_t(10), uint8_t(50), uint8_t(100)}) {
    brightnessPct = percent; wakeDisplay(); applyBrightness(); advance(200); tickDisplayDim();
    const uint8_t bright = g_displayContrast;
    assert(bright == oled::activeContrast(percent, false, false));
    advance(displayDimTimeoutMs); tickDisplayDim(); advance(200); tickDisplayDim();
    assert(isDisplayDim() && g_displayContrast <= bright);
    displaySleepNow(); assert(g_displayContrast <= oled::dimContrast(bright));
    brightnessPct = 100; applyBrightness(); advance(200); tickDisplayDim();
    assert(isDisplayAsleep() && g_displayContrast <= 3);
  }

  wakeDisplay(); advance(200); tickDisplayDim();
  timerStartPause(); advance(1000); timerStartPause();
  const uint32_t pausedRemaining = timerRemainingMs();
  assert(timerState() == TIMER_PAUSED && !timersBusy());
  advance(10000); assert(timerRemainingMs() == pausedRemaining); timerCancel();

  // Both AOD modes shut down at 10 minutes of physical stillness, even if a
  // notification/button woke the display in the meantime.
  for (uint8_t mode : {uint8_t(AOD_SMART), uint8_t(AOD_ALWAYS)}) {
    aodMode = mode; g_physicalIdle = 599999;
    wakeDisplay(); displaySleepNow(); assert(isDisplayAOD());
    g_nextWake = UINT32_MAX; tickDisplayDim();
    assert(isDisplayAOD() && g_nextWake <= 1);
    g_physicalIdle = 600000; tickDisplayDim(); assert(isDisplayOff());
    wakeDisplay(); // temporary alert wake does not erase physical stillness
    displaySleepNow(); assert(isDisplayOff());
  }

  // A failed OLED transfer aborts the frame immediately, and a recovered
  // panel is initialized again rather than trusting stale frame/config state.
  // Last-page brightness navigation and the daily policy use actual UI actions.
  g_physicalIdle = 0; wakeDisplay(); currentPage = PAGE_CLOCK;
  rtc.fakeNow = DateTime(2026, 10, 29, 12, 0, 0).unixtime();
  brightnessPct = brightnessSettings.base = 60; brightnessSettings.automatic = true;
  brightnessSettings.pending = false; brightnessSettings.revision = 0;
  handleButtonPress(BUTTON_BOTTOM_PRESS); assert(currentPage == PAGE_BRIGHTNESS);
  handleButtonPress(BUTTON_TOP_HOLD); assert(brightnessPct == 65 && brightnessSettings.pending);
  handleButtonPress(BUTTON_BOTTOM_HOLD); assert(currentPage == PAGE_BRIGHTNESS && brightnessPct == 60);
  assert(g_brightnessReports == 2 && !brightnessApplyRemote(1, 55, true));
  assert(brightnessApplyRemote(2, 60, true));
  assert(brightnessEffectivePercent() == 69); render("62_brightness_noon");
  // Real UI repeat: time gates, final-value sync, release/repress identity,
  // both-button suppression, limits, overlays and sleeping.
  int reports = g_brightnessReports;
  g_buttonHoldToken = 5;
  handleButtonPress(BUTTON_TOP_HOLD); assert(brightnessPct == 65 && g_brightnessReports == reports);
  advance(249); screenTick(); assert(brightnessPct == 65);
  advance(1); screenTick(); assert(brightnessPct == 70);
  advance(750); screenTick(); assert(brightnessPct == 75); // only one late step
  g_buttonHoldToken = 0; screenTick(); assert(g_brightnessReports == reports + 1);
  advance(500); screenTick(); assert(brightnessPct == 75);
  g_buttonHoldToken = 10; handleButtonPress(BUTTON_BOTTOM_HOLD); assert(brightnessPct == 70);
  advance(250); screenTick(); assert(brightnessPct == 65);
  g_buttonHoldToken = 14; advance(250); screenTick(); assert(brightnessPct == 65);
  advance(250); screenTick(); assert(brightnessPct == 65); // re-press needs a new hold
  handleButtonPress(BUTTON_BOTTOM_HOLD); assert(brightnessPct == 60);
  g_buttonHoldToken = 0; screenTick();
  g_buttonHoldToken = 17; handleButtonPress(BUTTON_TOP_HOLD); assert(brightnessPct == 65);
  g_buttonHoldToken = 0; advance(250); screenTick(); assert(brightnessPct == 65); // chord cancels
  g_buttonHoldToken = 21; handleButtonPress(BUTTON_TOP_HOLD); assert(brightnessPct == 70);
  callActive = true; callStartMs = millis(); screenShowCall(); advance(250); screenTick(); assert(brightnessPct == 70);
  callActive = false; screenEndCall(); advance(250); screenTick(); assert(brightnessPct == 70);
  g_buttonHoldToken = 0;
  brightnessPct = brightnessSettings.base = 100;
  g_buttonHoldToken = 25; reports = g_brightnessReports;
  handleButtonPress(BUTTON_TOP_HOLD); advance(500); screenTick(); assert(brightnessPct == 100);
  g_buttonHoldToken = 0; screenTick(); assert(g_brightnessReports == reports);
  brightnessPct = brightnessSettings.base = 0;
  g_buttonHoldToken = 30;
  handleButtonPress(BUTTON_BOTTOM_HOLD); advance(500); screenTick(); assert(brightnessPct == 0);
  g_buttonHoldToken = 0; screenTick();
  brightnessPct = brightnessSettings.base = 60;
  rtc.fakeNow = DateTime(2026, 10, 29, 19, 15, 0).unixtime();
  applyBrightness(); advance(200); tickDisplayDim();
  assert(brightnessEffectivePercent() == 48); render("63_brightness_evening");
  g_buttonHoldToken = 33; handleButtonPress(BUTTON_TOP_HOLD);
  displaySleepNow(); advance(250); screenTick(); assert(brightnessPct == 65 && isDisplayAsleep());
  g_buttonHoldToken = 0;
  displaySleepNow(); brightnessAdjust(5); advance(200); tickDisplayDim();
  assert(isDisplayAsleep() && g_displayContrast <= 3);
  wakeDisplay(); assert(currentPage == PAGE_CLOCK); // sleeping returns Home
  handleButtonPress(BUTTON_BOTTOM_PRESS); assert(currentPage == PAGE_BRIGHTNESS);
  handleButtonPress(BUTTON_TOP_PRESS); assert(currentPage == PAGE_CLOCK);

  // Full-day browsing, pagination beyond the 32-item cache, and selection
  // retention across both an in-window insertion and a cross-window move.
  rtc.fakeNow = DateTime(2026, 10, 29, 12, 0, 0).unixtime();
  const uint32_t date = rtc.fakeNow / 86400 * 86400, utcDate = date - 19800;
  const auto item = [&](int identity, int position) {
    calendar::Event e; e.identity = identity;
    e.start = utcDate + 7 * 3600 + (position % 40) * 900; e.end = e.start + 900;
    e.startOffset = e.endOffset = 19800;
    snprintf(e.title, sizeof(e.title), "Planning session %d", identity);
    snprintf(e.place, sizeof(e.place), "Meeting room");
    return e;
  };
  assert(agendaStore.begin(100, 0, date, 0, 40, 32, 1, utcDate, utcDate + 86400, 19800));
  for (int i = 0; i < 32; ++i) {
    auto e = item(1000 + i, i);
    if (i == 0) { e.allDay = true; e.start = utcDate; e.end = utcDate + 86400; }
    assert(agendaStore.item(100, i, e));
  }
  assert(agendaStore.commit(100, rtc.fakeNow));
  currentPage = PAGE_AGENDA; render("58_agenda_summary");
  handleButtonPress(BUTTON_TOP_HOLD); render("59_agenda_browse");
  for (int i = 0; i < 40; ++i) handleButtonPress(BUTTON_TOP_PRESS);
  assert(currentPage == PAGE_AGENDA && g_agendaDay == 0 && g_agendaCursor == 39 && g_agendaFetch);
  assert(agendaStore.begin(101, 0, date, 32, 40, 8, 1, utcDate, utcDate + 86400, 19800));
  for (int i = 0; i < 8; ++i) assert(agendaStore.item(101, i, item(1032 + i, 32 + i)));
  assert(agendaStore.commit(101, rtc.fakeNow)); render("60_agenda_more");
  handleButtonPress(BUTTON_BOTTOM_PRESS); assert(g_agendaCursor == 38 && g_agendaIdentity == 1038 && !g_agendaFetch);
  assert(agendaStore.begin(102, 0, date, 32, 41, 9, 1, utcDate, utcDate + 86400, 19800));
  assert(agendaStore.item(102, 0, item(5000, 31)));
  for (int i = 1; i < 9; ++i) assert(agendaStore.item(102, i, item(1031 + i, 31 + i)));
  assert(agendaStore.commit(102, rtc.fakeNow)); renderCurrentScreen();
  // Store commits are normally followed by markScreenDirty in the BLE dispatcher.
  markScreenDirty(); renderCurrentScreen();
  handleButtonPress(BUTTON_BOTTOM_PRESS); assert(g_agendaCursor == 38 && g_agendaIdentity == 1037);
  assert(agendaStore.begin(103, 0, date, 0, 80, 32, 0, utcDate, utcDate + 86400, 19800));
  for (int i = 0; i < 32; ++i) assert(agendaStore.item(103, i, item(2000 + i, i)));
  assert(agendaStore.commit(103, rtc.fakeNow)); markScreenDirty(); renderCurrentScreen();
  assert(g_agendaIdentity == 1037 && g_agendaFetch);
  assert(agendaStore.begin(104, 0, date, 32, 80, 32, 0, utcDate, utcDate + 86400, 19800));
  for (int i = 0; i < 32; ++i) assert(agendaStore.item(104, i, i == 28 ? item(1037, 37) : item(3000 + i, i)));
  assert(agendaStore.commit(104, rtc.fakeNow)); markScreenDirty(); renderCurrentScreen();
  handleButtonPress(BUTTON_BOTTOM_PRESS); assert(g_agendaCursor == 59);
  handleButtonPress(BUTTON_TOP_HOLD); assert(g_agendaDay == 1);
  assert(agendaStore.begin(105, 1, date + 86400, 0, 0, 0, 0, utcDate + 86400, utcDate + 172800, 19800));
  assert(agendaStore.commit(105, rtc.fakeNow)); render("61_agenda_tomorrow_empty");
  handleButtonPress(BUTTON_BOTTOM_HOLD); // browsing ends; normal carousel restored
  handleButtonPress(BUTTON_TOP_PRESS); assert(currentPage == PAGE_WEATHER);
  currentPage = PAGE_AGENDA; g_connected = false; render("65_agenda_offline"); g_connected = true;
  agendaStore.failure(0, 2); render("64_agenda_error");

  wakeDisplay(); gfxPanelReset();
  g_failDataWrites = true; markScreenDirty(); renderCurrentScreen();
  assert(g_failedDataWrites == 1 && gfxPanelFailing());
  tickDisplayDim(); assert(!displayHealthy());
  g_failDataWrites = false; advance(5000); tickDisplayDim();
  assert(displayHealthy());
  wakeDisplay();
  currentPage = PAGE_CLOCK;
  notifPush("Review", "Unread alert");
  const uint8_t unread = notifUnread();
  assert(unread > 0);
  handleButtonPress(BUTTON_TOP_PRESS);
  advance(DOUBLE_PRESS_MS); screenTick();
  handleButtonPress(BUTTON_TOP_DOUBLE);
  assert(currentPage == PAGE_CLOCK && notifUnread() == unread);
  handleButtonPress(BUTTON_TOP_PRESS);
  advance(DOUBLE_PRESS_MS + 1); screenTick();
  assert(currentPage == PAGE_ALERTS && notifUnread() == 0);

  updating = true; currentPage = PAGE_STEPS; stepsToday = 6240;
  handleButtonPress(BUTTON_TOP_HOLD); handleButtonPress(BUTTON_TOP_HOLD);
  handleButtonPress(BUTTON_TOP_PRESS);
  assert(currentPage == PAGE_STEPS && stepsToday == 6240);
  updating = false;
  printf("done\n");
  return 0;
}
