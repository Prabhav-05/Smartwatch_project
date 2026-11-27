#include "display.h"
#include "battery.h"
#include "brightness.h"
#include "clock.h"
#include "config.h"
#include "gfx.h"
#include "motion.h"
#include "power.h"
#include "protocol_parse.h"
#include "screen.h"
#include "oled_policy.h"

#include <stdio.h>
#include <string.h>

// =============================================================================
// display.cpp — U8g2 OLED setup, text helpers, dim/AOD state machine
// =============================================================================

// GME12896-03 has 128x96 visible pixels but requires the original MIDAS
// 128-row scan mapping. A 96-row multiplex override clips and shifts the image.
U8G2_SSD1327_MIDAS_128X128_F_HW_I2C u8g2(U8G2_R0, /* reset= */ U8X8_PIN_NONE);

static uint8_t activeContrast() {
  return oled::activeContrast(brightnessEffectivePercent(), clockInDndWindow(), batterySaverActive());
}
static oled::ContrastRamp contrastRamp;
static uint8_t contrastSent = 255;
static bool flashOn = false;
static uint8_t stateContrast();

static void tickContrast(bool immediate = false) {
  if (isDisplayOff()) return;
  const uint32_t now = millis();
  const uint8_t target = stateContrast();
  if (immediate) contrastRamp.reset(target, now);
  else contrastRamp.target(target, now, 180);
  const uint8_t value = contrastRamp.sample(now);
  if (value != contrastSent || immediate) { u8g2.setContrast(value); contrastSent = value; }
  if (contrastRamp.moving(now)) powerWakeWithin(20);
}
uint8_t displayCurrentContrast() { return contrastSent; }

// ---- Dim state (declared early: applyBrightness checks it) ------------------
// States:  BRIGHT (0) → DIM (1) → AOD (2) → OFF (3)
static uint8_t  dimState       = 0;
static uint32_t lastActivityMs = 0;
static uint32_t stateMs[4]     = {0, 0, 0, 0};  // time spent in each state
static uint32_t stateSinceMs   = 0;
static uint32_t renderCount    = 0;
uint32_t displayRenderCount() { return renderCount; }

static void setDimState(uint8_t s) {
  uint32_t now = millis();
  stateMs[dimState] += now - stateSinceMs;
  stateSinceMs = now;
  dimState = s;
}

void displayGetStateMs(uint32_t out[4]) {
  for (int i = 0; i < 4; i++) out[i] = stateMs[i];
  out[dimState] += millis() - stateSinceMs;
}

void applyBrightness() {
  // Updating a slider while asleep never powers the panel on or raises AOD.
  tickContrast();
}

// ---- Panel presence ------------------------------------------------------------
// The panel can be missing at boot or drop out later (a loose wire, a power
// dip). Unpowered, it forgets its whole configuration, so when it answers
// again it needs the full init sequence, not just new pixels.
static bool     panelReady   = false;  // initialized and switched on
static uint32_t panelCheckMs = 0;

static bool panelAnswers() {
  Wire.beginTransmission(OLED_ADDR);
  return Wire.endTransmission() == 0;
}

static uint8_t dimContrast() { return oled::dimContrast(activeContrast()); }

bool displayHealthy() { return panelReady && !gfxPanelFailing(); }

// (Re)initialize the panel and put it back in the dim/AOD machine's state.
// Not u8g2.begin(): its clear is a few hundred small transfers, and on a bus
// that fails each one stalls the CPU for the whole I2C timeout (the IDF driver
// busy-waits after a NACK). gfxFlush() gives up on the first failure. The
// panel stays off until it holds the last composed frame (black at boot).
static void panelInit() {
  u8g2.initDisplay();  // reset timing + init sequence; leaves the panel off
  Wire.setClock(OLED_I2C_HZ);
  gfxPanelReset();
  gfxFlush();
  if (gfxPanelFailing()) {
    Serial.println("[Display] Panel stopped answering during init - retrying");
    return;
  }
  panelReady = true;
  tickContrast(true);
  if (dimState != 3) u8g2.setPowerSave(0);
  markScreenDirty(true);
}

void displaySetup() {
  // U8g2 re-applies its own bus clock at the start of every transfer, and the
  // SSD1327 driver's default is 100 kHz — without this, every command (and the
  // old full-frame sendBuffer) silently ran at a quarter speed.
  u8g2.setBusClock(OLED_I2C_HZ);
  u8g2.enableUTF8Print();
  gfxInit();  // canvas self-test and a black frame; no panel traffic
  // Probe first, so a missing or unpowered panel costs one failed transfer
  // instead of a timeout on every command. tickDisplayDim() keeps looking.
  if (panelAnswers()) {
    panelInit();
    if (!panelReady) {  // answers, yet the init failed: a stuck I2C driver
      i2cRestart();
      panelInit();
    }
  } else {
    Serial.println("[Display] ERROR: no panel at 0x3C - check its power and SDA/SCL");
  }
}

void displayClear() { gfxClear(); }
void displayFlush() {
  ++renderCount;
  // Sparse border pulse leaves most OLED pixels black: no full-screen inversion.
  if (flashOn && dimState < 2) gfxLayer(GRAY_HI, [&] { u8g2.drawFrame(0, 0, OLED_WIDTH, OLED_HEIGHT); });
  gfxFlush();
}

// --- Fonts -------------------------------------------------------------------
void setFontDigitsXL() { u8g2.setFont(u8g2_font_logisoso42_tn); }
void setFontDigitsL()  { u8g2.setFont(u8g2_font_logisoso38_tn); }
void setFontDigitsM()  { u8g2.setFont(u8g2_font_logisoso28_tn); }
void setFontBig()      { u8g2.setFont(u8g2_font_helvB14_tf); }
void setFontMed()      { u8g2.setFont(u8g2_font_helvB10_tf); }
void setFontBold()     { u8g2.setFont(u8g2_font_helvB08_tf); }
void setFontBody()     { u8g2.setFont(u8g2_font_helvR08_tf); }
void setFontTiny()     { u8g2.setFont(u8g2_font_5x7_tf); }

// --- Text helpers ------------------------------------------------------------
static size_t utf8Len(unsigned char c) {
  if (c < 0x80) return 1;
  if ((c & 0xE0) == 0xC0) return 2;
  if ((c & 0xF0) == 0xE0) return 3;
  if ((c & 0xF8) == 0xF0) return 4;
  return 1;  // stray continuation byte: step over it
}

int textWidth(const char *s) { return u8g2.getUTF8Width(s); }

void drawCentered(int y, const char *s) {
  int w = textWidth(s);
  int x = (OLED_WIDTH > w) ? (OLED_WIDTH - w) / 2 : 0;
  u8g2.drawUTF8(x, y, s);
}

void drawRightAligned(int xRight, int y, const char *s) {
  int x = xRight - textWidth(s);
  u8g2.drawUTF8(x < 0 ? 0 : x, y, s);
}

void fitText(char *buf, size_t bufSize, int maxW) {
  if (bufSize < 3 || textWidth(buf) <= maxW) return;
  size_t len = strlen(buf);
  char tmp[128];
  while (len > 0) {
    // Step back one whole UTF-8 character.
    do { len--; } while (len > 0 && ((unsigned char)buf[len] & 0xC0) == 0x80);
    if (len + 3 > bufSize || len + 3 > sizeof(tmp)) continue;  // no room for ".." yet
    snprintf(tmp, sizeof(tmp), "%.*s..", (int)len, buf);
    if (textWidth(tmp) <= maxW) {
      memcpy(buf, tmp, len + 3);  // includes the terminator
      return;
    }
  }
  buf[0] = '\0';
}

uint8_t drawWrapped(int x, int y, int maxW, int lineH, const char *s, uint8_t maxLines) {
  char line[100];
  uint8_t lines = 0;
  const char *p = s;

  while (*p && lines < maxLines) {
    while (*p == ' ') p++;
    if (!*p) break;
    if (*p == '\n') { p++; continue; }

    // Grow the line one character at a time, remembering the last word break.
    size_t len = 0;
    const char *q = p;
    const char *breakSrc = nullptr;
    size_t breakLen = 0;
    bool overflow = false;
    while (*q && *q != '\n') {
      size_t cl = utf8Len((unsigned char)*q);
      if (len + cl >= sizeof(line)) { overflow = true; break; }
      memcpy(line + len, q, cl);
      line[len + cl] = '\0';
      if (textWidth(line) > maxW) { line[len] = '\0'; overflow = true; break; }
      len += cl;
      q += cl;
      if (*q == ' ' || *q == '\0' || *q == '\n') { breakSrc = q; breakLen = len; }
    }
    // Wrapped mid-word: back up to the last space if there was one.
    if (overflow && breakSrc && breakSrc > p) {
      q = breakSrc;
      len = breakLen;
      line[len] = '\0';
    }
    // A single glyph wider than the box: emit it anyway so we always advance.
    if (len == 0) {
      size_t cl = utf8Len((unsigned char)*p);
      memcpy(line, p, cl);
      line[cl] = '\0';
      len = cl;
      q = p + cl;
    }

    lines++;
    const char *rest = q;
    while (*rest == ' ') rest++;
    if (lines == maxLines && *rest) {
      // Last allowed line but text remains: shorten until "<text>.." fits.
      char probe[sizeof(line) + 3];
      size_t l = len;
      while (true) {
        snprintf(probe, sizeof(probe), "%.*s..", (int)l, line);
        if (l == 0 || textWidth(probe) <= maxW) break;
        do { l--; } while (l > 0 && ((unsigned char)line[l] & 0xC0) == 0x80);
      }
      snprintf(line, sizeof(line), "%s", probe);
    }
    u8g2.drawUTF8(x, y, line);
    y += lineH;
    p = q;
  }
  return lines;
}

// =============================================================================
// Auto-dim state machine — with Always-On Display (AOD)
// =============================================================================
// BRIGHT follows the user slider brightnessPct; DIM is 20% of that. When the
// idle timeout runs out the screen goes to AOD or OFF depending on aodMode:
//   OFF    → panel off straight away (raise wrist / press to wake)
//   SMART  → AOD, but off at night (the app's DND window) or after
//            SMART_STILL_OFF_MS without movement (watch on a table)
//   ALWAYS → AOD, off after 10 minutes of physical stillness
// Battery saver forces OFF behaviour. The panel draws next to nothing when off;
// raise to wake, a button or a notification brings it back.

static int8_t   aodShiftX      = 0;
static int8_t   aodShiftY      = 0;
static uint8_t  aodShiftDir    = 0;
static uint8_t  aodMinute      = 255;  // minute of the last AOD shift / night check

static uint8_t effectiveAodMode() {
  uint8_t mode = aodMode < AOD_MODE_COUNT ? aodMode : (uint8_t)AOD_SMART;
  // Battery saver forces OFF for SMART/OFF, but ALWAYS mode keeps its AOD —
  // the user explicitly chose always-on and gets the 10-min still-off as the
  // only power guard. Charging also overrides battery saver for SMART mode.
  if (batterySaverActive() && mode != AOD_ALWAYS) return AOD_OFF;
  return mode;
}

static uint32_t dimAfterMs() {
  if (screenWantsLongIdle()) return CAMERA_PAGE_IDLE_MS / 2;
  uint32_t d = (uint32_t)displayDimTimeoutMs;
  if (batterySaverActive() && d > SAVER_DIM_TIMEOUT_MS) d = SAVER_DIM_TIMEOUT_MS;
  return d;
}

// AOD (or off) a short dim phase after the bright one.
static uint32_t aodAfterMs() {
  if (screenWantsLongIdle()) return CAMERA_PAGE_IDLE_MS;
  return dimAfterMs() + DISPLAY_AOD_AFTER_DIM_MS;
}

static void enterOff(const char *why) {
  displayFlashStop();
  screenOnSleep();  // back to the clock for the next wake
  u8g2.setPowerSave(1);
  setDimState(3);
  Serial.printf("[Display] Panel OFF (%s)\n", why);
}

static void enterAod() {
  flashOn = false;
  aodMinute = clockNow().minute();
  setDimState(2);
  tickContrast(true);
  screenOnSleep();  // back to the clock, close any popup
  markScreenDirty(true);
  Serial.println("[Display] AOD — ultra-dim, pixel-shift active");
}

// Idle timeout reached: AOD or straight off?
static void goToSleep() {
  uint8_t mode = effectiveAodMode();
  if (mode == AOD_OFF) {
    enterOff(batterySaverActive() ? "battery saver" : "AOD disabled");
  } else if (watchCharging) {
    enterAod();
  } else if (mode == AOD_SMART && clockInDndWindow()) {
    enterOff("night");
  } else if (motionGetIdleTimeMs() >= SMART_STILL_OFF_MS) {
    enterOff("not moving");
  } else {
    enterAod();
  }
}

void wakeDisplay() {
  lastActivityMs = millis();
  uint8_t was = dimState;
  setDimState(0);
  tickContrast();
  if (was == 3) {
    u8g2.setPowerSave(0);
    applyBrightness();
    markScreenDirty();
    Serial.println("[Display] Wake from SCREEN OFF");
  } else if (was == 2) {
    applyBrightness();
    markScreenDirty();
    Serial.println("[Display] Wake from AOD");
  } else if (was == 1) {
    applyBrightness();
  }
}

void displayKeepAwake() {
  if (dimState <= 1) lastActivityMs = millis();
}

void displaySleepSoon() {
  if (dimState == 0) lastActivityMs = millis() - dimAfterMs();
  powerWakeWithin(0);  // re-evaluate now, not at the next scheduled wakeup
}

void displayPowerOff() {
  u8g2.setPowerSave(1);
  setDimState(3);
  displayFlashStop();
}

void displaySleepNow() {
  goToSleep();
}

// ---- Screen flash -------------------------------------------------------------------

static uint8_t  flashPulses = 0;    // per burst
static uint8_t  flashLeft = 0;      // phases left in this burst (on, off, on, …)
static bool     flashRepeat = false;
static uint32_t flashPhaseMs = 0;
static DisplayAlertOwner flashOwner = FLASH_NONE;

static uint8_t stateContrast() {
  const uint8_t active = activeContrast();
  if (dimState >= 2) return oled::aodContrast(active);
  if (flashOn) return oled::alertContrast(active, clockInDndWindow());
  return dimState == 0 ? active : oled::dimContrast(active);
}

static void setFlash(bool on) {
  flashOn = on;
  // Clear any inversion left by an older image/driver recovery.
  gfxPanelInvert(false);
  tickContrast();
  markScreenDirty();
}

bool displayFlashActive() { return flashLeft || flashRepeat || flashOn; }
DisplayAlertOwner displayFlashOwner() { return displayFlashActive() ? flashOwner : FLASH_NONE; }
void displayFlash(uint8_t pulses, bool repeat, DisplayAlertOwner owner) {
  if (!vibrationPct || !pulses || dimState >= 2) return;
  if (displayFlashActive() && owner < flashOwner) return;
  flashOwner = owner;
  flashPulses = pulses;
  flashLeft = (uint8_t)(pulses * 2);
  flashRepeat = repeat;
  flashPhaseMs = millis() - FLASH_PHASE_MS;
  powerWakeWithin(0);
}

void displayFlashStop(DisplayAlertOwner owner) {
  if (owner != FLASH_NONE && owner != flashOwner) return;
  flashLeft = 0; flashRepeat = false; flashOwner = FLASH_NONE;
  if (flashOn) setFlash(false);
}

static void tickFlash() {
  if (!flashLeft && !flashRepeat) return;
  if (dimState >= 2) {
    if (flashRepeat) {
      // A repeating flash (e.g. incoming call) should wake the screen each
      // burst — don't kill it just because the panel timed out.
      wakeDisplay();
    } else {
      // One-shot flash (e.g. a notification): panel is off, nothing to see.
      displayFlashStop();
      return;
    }
  }
  const uint32_t el = millis() - flashPhaseMs;
  if (flashLeft) {
    if (el >= FLASH_PHASE_MS) {
      setFlash(!flashOn);
      flashLeft--;
      flashPhaseMs = millis();
    }
    powerWakeWithin(flashLeft ? FLASH_PHASE_MS : FLASH_REPEAT_MS);
  } else if (flashOn) {
    setFlash(false);
  } else if (el >= FLASH_REPEAT_MS) {  // repeating: next burst
    flashLeft = (uint8_t)(flashPulses * 2);
    flashPhaseMs = millis() - FLASH_PHASE_MS;
    powerWakeWithin(0);
  } else {
    powerWakeWithin(FLASH_REPEAT_MS - el);
  }
}

void tickDisplayDim() {
  tickFlash();
  tickContrast();

  // Panel missing, or its pushes failing: probe it every few seconds. A panel
  // that stopped answering lost power (a loose wire) and forgot its setup, so
  // it gets the full init once it's back. Failed pushes while the panel still
  // answers: a bus glitch or a stuck I2C driver, so restart the driver and
  // resend the whole frame.
  if (!panelReady || gfxPanelFailing()) {
    // A transfer failure can mean the OLED lost power and its configuration.
    // Reinitialize it on recovery even if it answers the next probe.
    if (gfxPanelFailing()) panelReady = false;
    if (millis() - panelCheckMs >= 5000) {
      panelCheckMs = millis();
      if (!panelAnswers()) {
        panelReady = false;
      } else {
        if (gfxPanelFailing()) i2cRestart();
        Serial.println("[Display] Panel answering - initializing it");
        panelInit();
      }
    }
    powerWakeWithin(5000);
  }

  uint32_t idle = millis() - lastActivityMs;

  switch (dimState) {
    case 0:  // BRIGHT
      if (idle >= aodAfterMs()) {
        goToSleep();
      } else if (idle >= dimAfterMs()) {
        uint8_t dimC = dimContrast();
        setDimState(1);
        tickContrast();
        Serial.printf("[Display] Dim (contrast=%d)\n", dimC);
        powerWakeWithin(aodAfterMs() - idle);
      } else {
        powerWakeWithin(dimAfterMs() - idle);
      }
      break;

    case 1:  // DIM
      if (idle >= aodAfterMs()) goToSleep();
      else powerWakeWithin(aodAfterMs() - idle);
      break;

    case 2: {  // AOD — pixel shift + "should the panel be off now?" checks
      uint8_t mode = effectiveAodMode();
      uint32_t stillLimit = (mode == AOD_ALWAYS) ? ALWAYS_STILL_OFF_MS : SMART_STILL_OFF_MS;
      if (mode == AOD_OFF) {
        enterOff(batterySaverActive() ? "battery saver" : "AOD disabled");
        return;
      }
      if (!watchCharging && motionGetIdleTimeMs() >= stillLimit) {
        enterOff("not moving");
        return;
      }
      if (!watchCharging) powerWakeWithin(stillLimit - motionGetIdleTimeMs());
      // Once a minute, on the same wakeup as the AOD redraw: night check and
      // pixel shift (AOD_SHIFT_INTERVAL_MS).
      const uint8_t minute = clockNow().minute();
      if (minute != aodMinute) {
        aodMinute = minute;
        if (mode == AOD_SMART && clockInDndWindow() && !watchCharging) {
          enterOff("night");
          return;
        }
        switch (aodShiftDir % 4) {
          case 0: aodShiftX++; break;
          case 1: aodShiftY++; break;
          case 2: aodShiftX--; break;
          case 3: aodShiftY--; break;
        }
        aodShiftDir++;
        if (aodShiftX >  AOD_SHIFT_RANGE) aodShiftX =  AOD_SHIFT_RANGE;
        if (aodShiftX < -AOD_SHIFT_RANGE) aodShiftX = -AOD_SHIFT_RANGE;
        if (aodShiftY >  AOD_SHIFT_RANGE) aodShiftY =  AOD_SHIFT_RANGE;
        if (aodShiftY < -AOD_SHIFT_RANGE) aodShiftY = -AOD_SHIFT_RANGE;
        markScreenDirty();
      }
      break;
    }

    case 3:  // OFF — raise to wake, a button or a notification brings it back
      break;
  }
}

bool isDisplayAsleep() { return dimState >= 2; }
bool isDisplayDim()    { return dimState == 1; }
bool isDisplayAOD()    { return dimState == 2; }
bool isDisplayOff()    { return dimState == 3; }
int8_t getAodShiftX()  { return aodShiftX; }
int8_t getAodShiftY()  { return aodShiftY; }
