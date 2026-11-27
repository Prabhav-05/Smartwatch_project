#include "screen.h"
#include "ble_notify.h"
#include "brightness.h"
#include "battery.h"
#include "clock.h"
#include "config.h"
#include "display.h"
#include "gfx.h"
#include "icons.h"
#include "motion.h"
#include "motor.h"
#include "notifications.h"
#include "phone_data.h"
#include "power.h"
#include "protocol_parse.h"
#include "timers.h"
#include "ota.h"
#include "games.h"

#include <Arduino.h>

#include <stdio.h>
#include <string.h>

// =============================================================================
// screen.cpp — page carousel, popups and all page layouts
// =============================================================================
// Every layout draws in gray layers (see gfx.h): chrome in GRAY_DIM, secondary
// text in GRAY_MID, the thing you're meant to read in GRAY_HI.



Page currentPage = PAGE_CLOCK;

static bool     dirty = true;

static bool     popupActive = false;
static uint32_t popupStartMs = 0;
static uint32_t lastPopupBarMs = 0;

static bool     alertShown = false;   // timer / move alert overlay
static AlertKind alertKind = ALERT_TIMER;
static char     alertTitle[24] = {0};
static char     alertSub[32] = {0};
static uint32_t alertStartMs = 0;
static uint32_t lastFastMs = 0;       // stopwatch tenths / timer seconds redraw
struct PendingAlert { bool pending = false; char title[24] = {}; char sub[32] = {}; };
static PendingAlert pendingAlerts[2];
static bool pendingNotification = false;
static uint32_t lastAlertSecond = UINT32_MAX;
static void queueAlert(AlertKind kind, const char *title, const char *sub) {
  PendingAlert &pending = pendingAlerts[kind == ALERT_TIMER ? 0 : 1];
  pending.pending = true;
  snprintf(pending.title, sizeof(pending.title), "%s", title ? title : "");
  snprintf(pending.sub, sizeof(pending.sub), "%s", sub ? sub : "");
}

static bool     callShown = false;    // call overlay up (a press hides it, the call goes on)
static uint32_t callDeclineMs = 0;    // decline sent, waiting for CALL|0

static char     toastText[40] = {0};
static uint32_t toastUntilMs = 0;

static bool agendaBrowsing = false;
static uint8_t agendaDay = 0;
static uint16_t agendaCursor[2] = {65535, 65535};
static uint32_t agendaSelected[2] = {}, agendaSelectedStart[2] = {}, agendaVersion[2] = {};
static bool agendaRelocating[2] = {};
static uint32_t agendaRequestMs = 0;
static uint8_t agendaRequestedDay = 255;
static uint16_t agendaRequestedCursor = 0;
static uint32_t alertsEnteredMs = 0;
static bool alertsAwaitingRead = false;
static uint8_t  alertsIndex = 0;
static uint32_t syncRequestMs = 0;    // weather refresh asked, waiting for WX|
static uint32_t stepsResetArmMs = 0;  // first hold on the steps page
static uint32_t camOpenSentMs = 0;
static uint32_t camPageEnteredMs = 0; // open the phone camera only after a dwell
static uint32_t ringRequestMs = 0;    // ring asked, waiting for PHONE|1

static uint8_t  lastSecond = 255;
static uint8_t  lastMinute = 255;
static uint32_t lastAnimMs = 0;
static uint8_t  animFrame = 0;

static int16_t  titleScrollX = 0;
static int16_t  artistScrollX = 0;
static uint16_t titleW = 0;
static uint16_t artistW = 0;
static uint32_t lastScrollMs = 0;

#define MARQUEE_GAP        30
#define MARQUEE_STEP       2
#define MARQUEE_TICK_MS    120
#define POPUP_BAR_TICK_MS  125
#define ANIM_TICK_MS       400
#define TOAST_MS           1600
#define CAM_SAVED_SHOW_MS  3000
#define CAM_OPENING_MS     6000
#define CAM_DWELL_MS       1500   // passing through the page must not pop the camera
#define RING_REQUEST_MS    4000
#define GRAY_AOD_SECONDARY 11   // AOD runs at contrast 3, so keep levels high
#define GRAY_AOD_TRACK     5

static const char *const DAY_SHORT[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
static const char *const MONTH_SHORT[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                            "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
static const char *const WATCHFACE_NAMES[WATCHFACE_COUNT] = {"Digital", "Minimal", "Classic", "Bold"};

static const char *dayShort(uint8_t d) { return DAY_SHORT[d > 6 ? 0 : d]; }
static const char *monthShort(uint8_t m) { return MONTH_SHORT[(m < 1 || m > 12) ? 0 : m - 1]; }

static int tempInUnits(int c) {
  if (!unitsImperial) return c;
  return (c * 9 + (c >= 0 ? 2 : -2)) / 5 + 32;
}

static void fmtThousands(uint32_t v, char *out, size_t n) {
  if (v < 1000UL)            snprintf(out, n, "%lu", (unsigned long)v);
  else if (v < 1000000UL)    snprintf(out, n, "%lu,%03lu", (unsigned long)(v / 1000), (unsigned long)(v % 1000));
  else                       snprintf(out, n, "%lu,%03lu,%03lu", (unsigned long)(v / 1000000),
                                      (unsigned long)((v / 1000) % 1000), (unsigned long)(v % 1000));
}

static void fmtShortCount(uint32_t v, char *out, size_t n) {
  if (v < 1000UL) snprintf(out, n, "%lu", (unsigned long)v);
  else            snprintf(out, n, "%lu.%luk", (unsigned long)(v / 1000), (unsigned long)((v % 1000) / 100));
}

static void fmtTime(const DateTime &t, char *out, size_t n) {
  if (!clockValid()) snprintf(out, n, "--:--");  // not synced yet after a reboot
  else               snprintf(out, n, "%02d:%02d", t.hour(), t.minute());
}

// ---- Shared chrome ---------------------------------------------------------------

static void drawHeader(const char *title, const DateTime &now) {
  char t[6];
  fmtTime(now, t, sizeof(t));
  gfxLayer(GRAY_HI, [&] { setFontBold(); u8g2.drawUTF8(2, 9, title); });
  int timeX = 0;
  gfxLayer(GRAY_MID, [&] { setFontTiny(); timeX = 117 - textWidth(t); u8g2.drawStr(timeX, 8, t); });
  if (watchBatteryPct >= 0) {
    const bool low = watchBatteryPct <= 15 && !watchCharging;
    gfxLayer(low ? GRAY_HI : GRAY_MID, [&] {
      if (watchCharging) iconBolt(timeX - 21, 1);
      iconBattery(timeX - 15, 2, watchBatteryPct);
    });
  }
  gfxLayer(bleConnected() ? GRAY_MID : GRAY_DIM, [&] { iconBle(121, 0); });
  gfxLayer(GRAY_DIM, [&] { u8g2.drawHLine(0, 12, OLED_WIDTH); });
}

// "hold" hints along the bottom: a small ▲ (top button) or ▼ (bottom) + text.
static int holdHintWidth(const char *text) { return text ? 7 + textWidth(text) : 0; }

static void drawHoldHint(int x, int y, bool up, const char *text) {
  for (int r = 0; r < 3; r++) {  // 3-row arrow, 1/3/5 px wide
    const int ay = up ? y - 4 + r : y - 2 - r;
    u8g2.drawHLine(x + 2 - r, ay, 2 * r + 1);
  }
  u8g2.drawStr(x + 7, y, text);
}

static void drawHoldHints(const char *top, const char *bottom) {
  gfxLayer(GRAY_MID, [&] {
    setFontTiny();
    const int gap = top && bottom ? 10 : 0;
    const int w = holdHintWidth(top) + holdHintWidth(bottom) + gap;
    int x = (OLED_WIDTH - w) / 2;
    if (top) {
      drawHoldHint(x, 88, true, top);
      x += holdHintWidth(top) + gap;
    }
    if (bottom) drawHoldHint(x, 88, false, bottom);
  });
}

static void drawPageDots() {
  const int gap = 6;
  const int x0 = (OLED_WIDTH - ((PAGE_COUNT - 1) * gap + 2)) / 2;
  gfxLayer(GRAY_DIM, [&] {
    for (int i = 0; i < PAGE_COUNT; i++)
      if (i != currentPage) u8g2.drawBox(x0 + i * gap, 93, 2, 2);
  });
  gfxLayer(GRAY_HI, [&] { u8g2.drawBox(x0 + currentPage * gap - 1, 93, 4, 2); });
}

// ---- Batteries ------------------------------------------------------------------
// One item = device glyph [+ bolt] + "76%". Low and not charging → bright.
// The watch's own battery shows "--%" while its reading is invalid (a fault on
// D1), so a missing number never looks like a missing feature.

static void battText(char *t, size_t n, int pct) {
  if (pct >= 0) snprintf(t, n, "%d%%", pct);
  else          snprintf(t, n, "--%%");
}

static bool showWatchBattery() { return PIN_BATTERY_ADC >= 0 || watchBatteryPct >= 0; }

struct BattItem {
  bool watch;
  int pct;
  bool charging;
};

static int battItemWidth(const BattItem &b) {
  char t[6];
  battText(t, sizeof(t), b.pct);
  setFontTiny();
  return (b.watch ? 9 : 7) + (b.charging ? 6 : 0) + textWidth(t);
}

// x = left edge, y = text baseline (tiny font).
static void drawBattItem(int x, int y, const BattItem &b, uint8_t gray) {
  const uint8_t g = (b.pct >= 0 && b.pct <= 15 && !b.charging) ? GRAY_HI : gray;
  char t[6];
  battText(t, sizeof(t), b.pct);
  gfxLayer(g, [&] {
    if (b.watch) iconWatchSmall(x, y - 8);
    else         iconPhoneSmall(x, y - 7);
    int tx = x + (b.watch ? 9 : 7);
    if (b.charging) {
      iconBolt(tx, y - 7);
      tx += 6;
    }
    setFontTiny();
    u8g2.drawStr(tx, y, t);
  });
}

static int collectBatteries(BattItem *out) {
  int n = 0;
  if (showWatchBattery()) out[n++] = {true, watchBatteryPct, watchCharging};
  if (phoneBatteryLevel >= 0) out[n++] = {false, phoneBatteryLevel, phoneCharging};
  return n;
}

// Watch then phone, right-aligned to xRight. Returns the left edge used.
static int drawBatteriesRight(int xRight, int y, uint8_t gray) {
  BattItem items[2];
  int n = collectBatteries(items);
  int x = xRight;
  for (int i = n - 1; i >= 0; i--) {
    x -= battItemWidth(items[i]);
    drawBattItem(x, y, items[i], gray);
    x -= 5;
  }
  return x;
}

static void drawBatteriesCentered(int cx, int y, uint8_t gray) {
  BattItem items[2];
  int n = collectBatteries(items);
  int total = 0;
  for (int i = 0; i < n; i++) total += battItemWidth(items[i]) + (i ? 6 : 0);
  int x = cx - total / 2;
  for (int i = 0; i < n; i++) {
    drawBattItem(x, y, items[i], gray);
    x += battItemWidth(items[i]) + 6;
  }
}

// Status row used by the digital face: BLE, DND, unread count, both batteries.
static void drawStatusRow() {
  gfxLayer(bleConnected() ? GRAY_MID : GRAY_DIM, [&] { iconBle(2, 0); });
  int x = 11;
  if (dndEnabled) {
    gfxLayer(GRAY_MID, [&] { setFontTiny(); u8g2.drawStr(x, 8, "DND"); });
    x += 19;
  }
  uint8_t unread = notifUnread();
  if (unread) {
    char n[4];
    snprintf(n, sizeof(n), "%u", unread);
    gfxLayer(GRAY_HI, [&] {
      iconBell(x + 3, 4, 8);
      setFontTiny();
      u8g2.drawStr(x + 8, 8, n);
    });
  }
  drawBatteriesRight(OLED_WIDTH - 2, 8, GRAY_MID);
}

static void drawMarquee(int y, const char *text, int16_t &scrollX, uint16_t &cachedW) {
  uint16_t w = (uint16_t)textWidth(text);
  if (w != cachedW) {
    cachedW = w;
    scrollX = 0;
  }
  if (w <= OLED_WIDTH - 4) {
    drawCentered(y, text);
    return;
  }
  u8g2.setClipWindow(2, y - 14, OLED_WIDTH - 2, y + 4);
  u8g2.drawUTF8(2 - scrollX, y, text);
  u8g2.drawUTF8(2 - scrollX + w + MARQUEE_GAP, y, text);
  u8g2.setMaxClipWindow();
}

// =============================================================================
// Clock faces
// =============================================================================

static void renderClockDigital(const DateTime &now) {
  drawStatusRow();

  char tb[6];
  fmtTime(now, tb, sizeof(tb));
  gfxLayer(GRAY_HI, [&] { setFontDigitsL(); drawCentered(51, tb); });

  char db[16];
  snprintf(db, sizeof(db), "%s %d %s", dayShort(now.dayOfTheWeek()), now.day(), monthShort(now.month()));
  gfxLayer(GRAY_MID, [&] { setFontBold(); drawCentered(64, db); });

  // Info row: weather on the left, steps on the right.
  if (weather.valid) {
    char w[10];
    snprintf(w, sizeof(w), "%d\xC2\xB0", tempInUnits(weather.tempC));
    drawWeatherIcon(4, 67, 15, weather.icon, weather.isDay);
    gfxLayer(weatherIsStale() ? GRAY_MID : GRAY_HI, [&] { setFontBold(); u8g2.drawUTF8(21, 79, w); });
  } else {
    gfxLayer(GRAY_MID, [&] { setFontBold(); u8g2.drawUTF8(6, 79, "--\xC2\xB0"); });
  }
  char s[12];
  fmtThousands(stepsToday, s, sizeof(s));
  int sw = 0;
  gfxLayer(GRAY_HI, [&] { setFontBold(); sw = textWidth(s); drawRightAligned(122, 79, s); });
  gfxLayer(GRAY_MID, [&] { iconSteps(122 - sw - 12, 70); });

  // Seconds: the original watch's dotted track that fills up over the minute.
  const int secY = 87;
  int filled = (OLED_WIDTH * now.second()) / 60;
  gfxLayer(GRAY_MID, [&] {
    for (int x = 0; x < OLED_WIDTH; x += 4) u8g2.drawPixel(x, secY);
  });
  if (filled > 0) gfxLayer(GRAY_HI, [&] { u8g2.drawBox(0, secY - 2, filled, 3); });

  drawPageDots();
}

static void renderClockMinimal(const DateTime &now) {
  char tb[6];
  fmtTime(now, tb, sizeof(tb));
  gfxLayer(GRAY_HI, [&] { setFontDigitsXL(); drawCentered(58, tb); });

  char db[16];
  snprintf(db, sizeof(db), "%s %d %s", dayShort(now.dayOfTheWeek()), now.day(), monthShort(now.month()));
  gfxLayer(GRAY_MID, [&] { setFontBold(); drawCentered(74, db); });

  drawBatteriesCentered(OLED_WIDTH / 2, 87, GRAY_MID);
  if (notifUnread()) gfxLayer(GRAY_HI, [&] { iconBell(122, 5, 8); });
  drawPageDots();
}

static void drawHand(int cx, int cy, int len, int deg, int thick) {
  int x2, y2;
  polarPoint(cx, cy, len, deg, x2, y2);
  u8g2.drawLine(cx, cy, x2, y2);
  if (thick >= 2) {
    u8g2.drawLine(cx + 1, cy, x2 + 1, y2);
    u8g2.drawLine(cx, cy + 1, x2, y2 + 1);
  }
  if (thick >= 3) {
    u8g2.drawLine(cx - 1, cy, x2 - 1, y2);
    u8g2.drawLine(cx, cy - 1, x2, y2 - 1);
  }
}

static void renderClockClassic(const DateTime &now) {
  const int cx = 64, cy = 47, R = 42;

  gfxLayer(GRAY_DIM, [&] {
    u8g2.drawCircle(cx, cy, R);
    for (int m = 0; m < 60; m++) {
      if (m % 5 == 0) continue;
      int x, y;
      polarPoint(cx, cy, R - 2, m * 6, x, y);
      u8g2.drawPixel(x, y);
    }
  });

  gfxLayer(GRAY_MID, [&] {
    for (int h = 0; h < 12; h++) {
      int x1, y1, x2, y2;
      polarPoint(cx, cy, R - 1, h * 30, x1, y1);
      polarPoint(cx, cy, R - (h % 3 == 0 ? 8 : 5), h * 30, x2, y2);
      u8g2.drawLine(x1, y1, x2, y2);
      if (h % 3 == 0) u8g2.drawLine(x1 + 1, y1, x2 + 1, y2);
    }
    // Date window at 3 o'clock
    char d[3];
    snprintf(d, sizeof(d), "%d", now.day());
    setFontTiny();
    int w = textWidth(d);
    u8g2.drawFrame(cx + 17, cy - 5, 15, 11);
    u8g2.drawStr(cx + 17 + (15 - w) / 2, cy + 3, d);
  });

  int hDeg = (now.hour() % 12) * 30 + now.minute() / 2;
  int mDeg = now.minute() * 6 + now.second() / 10;
  int sDeg = now.second() * 6;
  gfxLayer(GRAY_HI, [&] {
    drawHand(cx, cy, R - 20, hDeg, 3);
    drawHand(cx, cy, R - 9, mDeg, 2);
  });
  gfxLayer(GRAY_MID, [&] {
    drawHand(cx, cy, R - 5, sDeg, 1);
    int tx, ty;
    polarPoint(cx, cy, 8, sDeg + 180, tx, ty);
    u8g2.drawLine(cx, cy, tx, ty);
  });
  gfxLayer(GRAY_HI, [&] { u8g2.drawDisc(cx, cy, 3); });
  gfxLayer(GRAY_OFF, [&] { u8g2.drawDisc(cx, cy, 1); });

  if (notifUnread()) gfxLayer(GRAY_HI, [&] { iconBell(6, 5, 8); });
  gfxLayer(bleConnected() ? GRAY_MID : GRAY_DIM, [&] { iconBle(121, 0); });
  // Batteries in the bottom corners (the dial leaves them free).
  if (showWatchBattery()) drawBattItem(2, 92, {true, watchBatteryPct, watchCharging}, GRAY_MID);
  if (phoneBatteryLevel >= 0) {
    BattItem p = {false, phoneBatteryLevel, phoneCharging};
    drawBattItem(OLED_WIDTH - 2 - battItemWidth(p), 92, p, GRAY_MID);
  }
  drawPageDots();
}

static void renderClockBold(const DateTime &now) {
  char hh[3], mm[3];
  snprintf(hh, sizeof(hh), "%02d", now.hour());
  snprintf(mm, sizeof(mm), "%02d", now.minute());
  gfxLayer(GRAY_HI, [&] { setFontDigitsXL(); u8g2.drawStr(2, 44, hh); });
  gfxLayer(GRAY_MID, [&] { setFontDigitsXL(); u8g2.drawStr(2, 90, mm); });

  const int rx = 64;
  gfxLayer(GRAY_HI, [&] { setFontBig(); u8g2.drawStr(rx, 20, dayShort(now.dayOfTheWeek())); });
  char d[10];
  snprintf(d, sizeof(d), "%d %s", now.day(), monthShort(now.month()));
  gfxLayer(GRAY_MID, [&] { setFontBold(); u8g2.drawStr(rx, 33, d); });
  gfxLayer(GRAY_DIM, [&] { u8g2.drawHLine(rx, 39, OLED_WIDTH - rx - 2); });

  if (weather.valid) {
    drawWeatherIcon(rx, 43, 14, weather.icon, weather.isDay);
    char w[8];
    snprintf(w, sizeof(w), "%d\xC2\xB0", tempInUnits(weather.tempC));
    gfxLayer(GRAY_HI, [&] { setFontBold(); u8g2.drawUTF8(rx + 17, 55, w); });
  }
  char s[12];
  fmtShortCount(stepsToday, s, sizeof(s));
  gfxLayer(GRAY_MID, [&] { iconSteps(rx + 2, 63); });
  gfxLayer(GRAY_HI, [&] { setFontBold(); u8g2.drawStr(rx + 17, 72, s); });

  drawBatteriesRight(OLED_WIDTH - 2, 88, GRAY_MID);
  if (notifUnread()) gfxLayer(GRAY_HI, [&] { iconBell(113, 5, 8); });
  gfxLayer(bleConnected() ? GRAY_MID : GRAY_DIM, [&] { iconBle(121, 0); });
  drawPageDots();
}

// Shown on every face until the phone has sent the time after a reboot.
static void renderClockUnsynced() {
  drawStatusRow();
  gfxLayer(GRAY_MID, [&] { setFontDigitsL(); drawCentered(54, "--:--"); });
  gfxLayer(GRAY_HI, [&] {
    setFontBold();
    drawCentered(72, bleConnected() ? "Getting time..." : "Connect your phone");
  });
  drawPageDots();
}

// Directions while Maps navigates: the turn arrow, the distance to it, the
// instruction and Maps' own "time · distance · ETA" line.
static void renderNav(const DateTime &now) {
  char t[6];
  fmtTime(now, t, sizeof(t));
  gfxLayer(GRAY_MID, [&] { setFontTiny(); drawCentered(8, t); });
  gfxLayer(GRAY_HI, [&] { iconTurn(24, 33, 32, navTurn); });
  char dist[sizeof(navDist)];
  snprintf(dist, sizeof(dist), "%s", navDist);
  gfxLayer(GRAY_HI, [&] {
    setFontBig();
    if (textWidth(dist) > OLED_WIDTH - 50) setFontMed();
    fitText(dist, sizeof(dist), OLED_WIDTH - 50);
    u8g2.drawUTF8(48, 39, dist);
  });
  gfxLayer(GRAY_HI, [&] { setFontBody(); drawWrapped(3, 62, OLED_WIDTH - 6, 11, navText, 2); });
  char eta[sizeof(navEta)];
  snprintf(eta, sizeof(eta), "%s", navEta);
  gfxLayer(GRAY_MID, [&] {
    setFontTiny();
    fitText(eta, sizeof(eta), OLED_WIDTH - 4);
    drawCentered(88, eta);
  });
}

static void renderClock(const DateTime &now) {
  if (!clockValid()) {
    renderClockUnsynced();
    return;
  }
  if (navActive) {
    renderNav(now);
    return;
  }
  switch (watchfaceStyle) {
    case WATCHFACE_MINIMAL: renderClockMinimal(now); break;
    case WATCHFACE_CLASSIC: renderClockClassic(now); break;
    case WATCHFACE_BOLD:    renderClockBold(now);    break;
    case WATCHFACE_DIGITAL:
    default:                renderClockDigital(now); break;
  }
}

// =============================================================================
// Always-on display
// =============================================================================

// Initials of the apps with unread notifications ("WMG"), newest first.
static void unreadInitials(char *out, size_t n) {
  size_t len = 0;
  uint8_t unread = notifUnread();
  for (uint8_t i = 0; i < unread && i < notifCount() && len + 1 < n && len < 4; i++) {
    const NotifEntry *e = notifGet(i);
    char c = e->app[0];
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c < 'A' || c > 'Z') c = '#';
    if (!memchr(out, c, len)) out[len++] = c;
  }
  out[len] = '\0';
}

// Each watch face has its own AOD: the same layout idea with few lit pixels
// (outline digits, thin hands, dim secondary text) so it costs little power
// and can't burn in. Everything moves together with the AOD pixel shift.

// Digital: outline digits, date, batteries, unread apps, and a steps bar — or
// the song while music is playing.
static void renderAodDigital(const DateTime &now, int sx, int sy) {
  char tb[6];
  fmtTime(now, tb, sizeof(tb));
  gfxOutlineLayer(GRAY_HI, [&] {
    setFontDigitsL();
    u8g2.drawStr((OLED_WIDTH - textWidth(tb)) / 2 + sx, 46 + sy, tb);
  });

  char db[24];
  if (clockValid())
    snprintf(db, sizeof(db), "%s %d %s", dayShort(now.dayOfTheWeek()), now.day(), monthShort(now.month()));
  else
    snprintf(db, sizeof(db), "Connect your phone");
  gfxLayer(GRAY_AOD_SECONDARY, [&] {
    setFontTiny();
    u8g2.drawStr((OLED_WIDTH - textWidth(db)) / 2 + sx, 59 + sy, db);
  });

  // Status line: batteries, then unread app initials.
  BattItem items[2];
  int n = collectBatteries(items);
  char initials[6] = {0};
  unreadInitials(initials, sizeof(initials));
  setFontTiny();
  int total = 0;
  for (int i = 0; i < n; i++) total += battItemWidth(items[i]) + 6;
  int initialsW = initials[0] ? 9 + textWidth(initials) : 0;
  total += initialsW;
  if (total > 0) total -= (initialsW ? 0 : 6);
  int x = (OLED_WIDTH - total) / 2 + sx;
  for (int i = 0; i < n; i++) {
    drawBattItem(x, 72 + sy, items[i], GRAY_AOD_SECONDARY);
    x += battItemWidth(items[i]) + 6;
  }
  if (initials[0]) {
    gfxLayer(GRAY_HI, [&] {
      iconBell(x + 3, 68 + sy, 8);
      setFontTiny();
      u8g2.drawStr(x + 9, 72 + sy, initials);
    });
  }

  // Bottom: the song while music plays, otherwise today's steps.
  if (mediaIsPlaying && mediaTitle[0]) {
    char song[48];
    snprintf(song, sizeof(song), "%s", mediaTitle);
    gfxLayer(GRAY_AOD_SECONDARY, [&] {
      setFontTiny();
      fitText(song, sizeof(song), OLED_WIDTH - 24);
      int w = textWidth(song) + 8;
      int left = (OLED_WIDTH - w) / 2 + sx;
      iconNote(left + 2, 81 + sy, 8);
      u8g2.drawUTF8(left + 8, 85 + sy, song);
    });
  } else {
    const int barW = 60;
    const int left = (OLED_WIDTH - barW) / 2 + sx;
    uint32_t filled = stepGoal ? (stepsToday * (uint32_t)barW) / stepGoal : 0;
    if (filled > (uint32_t)barW) filled = barW;
    gfxLayer(GRAY_AOD_TRACK, [&] { u8g2.drawHLine(left, 82 + sy, barW); });
    if (filled) gfxLayer(GRAY_AOD_SECONDARY, [&] { u8g2.drawBox(left, 81 + sy, filled, 2); });
  }
}

// One dot for "unread notifications": the minimal faces have no room for more.
static void drawAodUnreadDot(int x, int y) {
  if (notifUnread()) gfxLayer(GRAY_HI, [&] { u8g2.drawDisc(x, y, 1); });
}

// Minimal: the big time and the date, nothing else.
static void renderAodMinimal(const DateTime &now, int sx, int sy) {
  char tb[6];
  fmtTime(now, tb, sizeof(tb));
  gfxOutlineLayer(GRAY_HI, [&] {
    setFontDigitsXL();
    u8g2.drawStr((OLED_WIDTH - textWidth(tb)) / 2 + sx, 58 + sy, tb);
  });
  char db[16];
  snprintf(db, sizeof(db), "%s %d", dayShort(now.dayOfTheWeek()), now.day());
  gfxLayer(GRAY_AOD_SECONDARY, [&] {
    setFontTiny();
    u8g2.drawStr((OLED_WIDTH - textWidth(db)) / 2 + sx, 74 + sy, db);
  });
  drawAodUnreadDot(64 + sx, 84 + sy);
}

// Classic: hour and minute hands over four quarter marks and dotted hours.
static void renderAodClassic(const DateTime &now, int sx, int sy) {
  const int cx = 64 + sx, cy = 47 + sy, R = 40;
  gfxLayer(GRAY_AOD_SECONDARY, [&] {
    for (int h = 0; h < 12; h++) {
      int x1, y1, x2, y2;
      polarPoint(cx, cy, R, h * 30, x1, y1);
      if (h % 3 == 0) {
        polarPoint(cx, cy, R - 5, h * 30, x2, y2);
        u8g2.drawLine(x1, y1, x2, y2);
      } else {
        u8g2.drawPixel(x1, y1);
      }
    }
    char d[3];
    snprintf(d, sizeof(d), "%d", now.day());
    setFontTiny();
    u8g2.drawStr(cx + 22, cy + 3, d);
  });
  const int hDeg = (now.hour() % 12) * 30 + now.minute() / 2;
  const int mDeg = now.minute() * 6;
  gfxLayer(GRAY_HI, [&] {
    drawHand(cx, cy, R - 18, hDeg, 2);
    drawHand(cx, cy, R - 7, mDeg, 1);
    u8g2.drawCircle(cx, cy, 2);
  });
  drawAodUnreadDot(cx, cy - 25);
}

// Bold: stacked outline hours over minutes, day and date, steps.
static void renderAodBold(const DateTime &now, int sx, int sy) {
  char hh[3], mm[3];
  snprintf(hh, sizeof(hh), "%02d", now.hour());
  snprintf(mm, sizeof(mm), "%02d", now.minute());
  gfxOutlineLayer(GRAY_HI, [&] { setFontDigitsXL(); u8g2.drawStr(4 + sx, 44 + sy, hh); });
  gfxOutlineLayer(GRAY_AOD_SECONDARY, [&] { setFontDigitsXL(); u8g2.drawStr(4 + sx, 90 + sy, mm); });
  const int rx = 68 + sx;
  char d[12], s[12];
  snprintf(d, sizeof(d), "%d %s", now.day(), monthShort(now.month()));
  fmtShortCount(stepsToday, s, sizeof(s));
  gfxLayer(GRAY_AOD_SECONDARY, [&] {
    setFontTiny();
    u8g2.drawStr(rx, 22 + sy, dayShort(now.dayOfTheWeek()));
    u8g2.drawStr(rx, 32 + sy, d);
    u8g2.drawStr(rx, 72 + sy, s);
  });
  drawAodUnreadDot(rx + 2, 52 + sy);
}

// While navigating: the arrow, the distance and the time, few pixels.
static void renderAodNav(const DateTime &now, int sx, int sy) {
  gfxLayer(GRAY_HI, [&] { iconTurn(64 + sx, 32 + sy, 30, navTurn); });
  char dist[sizeof(navDist)];
  snprintf(dist, sizeof(dist), "%s", navDist);
  gfxLayer(GRAY_HI, [&] {
    setFontBold();
    fitText(dist, sizeof(dist), OLED_WIDTH - 8);
    u8g2.drawUTF8((OLED_WIDTH - textWidth(dist)) / 2 + sx, 64 + sy, dist);
  });
  char tb[6];
  fmtTime(now, tb, sizeof(tb));
  gfxLayer(GRAY_AOD_SECONDARY, [&] {
    setFontTiny();
    u8g2.drawStr((OLED_WIDTH - textWidth(tb)) / 2 + sx, 80 + sy, tb);
  });
}

static void renderAOD(const DateTime &now) {
  const int sx = getAodShiftX();
  const int sy = getAodShiftY();
  if (navActive && clockValid()) {
    renderAodNav(now, sx, sy);
    return;
  }
  if (!clockValid()) {  // the digital AOD says "Connect your phone"
    renderAodDigital(now, sx, sy);
    return;
  }
  switch (watchfaceStyle) {
    case WATCHFACE_MINIMAL: renderAodMinimal(now, sx, sy); break;
    case WATCHFACE_CLASSIC: renderAodClassic(now, sx, sy); break;
    case WATCHFACE_BOLD:    renderAodBold(now, sx, sy);    break;
    case WATCHFACE_DIGITAL:
    default:                renderAodDigital(now, sx, sy); break;
  }
}

// =============================================================================
// Pages
// =============================================================================

static void renderAlerts(const DateTime &now) {
  drawHeader("Alerts", now);
  uint8_t n = notifCount();
  if (n == 0) {
    gfxLayer(GRAY_DIM, [&] { iconBell(64, 44, 24); });
    gfxLayer(GRAY_MID, [&] { setFontBold(); drawCentered(76, "No notifications"); });
    drawPageDots();
    return;
  }
  if (alertsIndex >= n) alertsIndex = 0;
  const NotifEntry *e = notifGet(alertsIndex);

  char age[8];
  notifAgeText(e, age, sizeof(age));
  char meta[20];
  snprintf(meta, sizeof(meta), "%u/%u  %s", alertsIndex + 1, n, age);
  int metaW = 0;
  gfxLayer(GRAY_MID, [&] { setFontTiny(); metaW = textWidth(meta); drawRightAligned(126, 24, meta); });

  char app[32];
  snprintf(app, sizeof(app), "%s", e->app);
  gfxLayer(GRAY_HI, [&] {
    setFontBold();
    fitText(app, sizeof(app), OLED_WIDTH - 8 - metaW);
    u8g2.drawUTF8(2, 25, app);
  });
  gfxLayer(GRAY_HI, [&] { setFontBody(); drawWrapped(2, 38, OLED_WIDTH - 4, 11, e->text, 5); });
  drawPageDots();
}

static void renderWeather(const DateTime &now) {
  drawHeader("Weather", now);
  const bool updating = syncRequestMs != 0;

  if (!weather.valid) {
    drawWeatherIcon(48, 18, 32, WX_CLOUDY, true);
    const char *msg = updating ? "Updating..." : (bleConnected() ? "Waiting for phone" : "Phone not connected");
    gfxLayer(GRAY_MID, [&] { setFontBold(); drawCentered(66, msg); });
    gfxLayer(GRAY_MID, [&] { setFontTiny(); drawCentered(78, "hold to refresh"); });
    drawPageDots();
    return;
  }

  drawWeatherIcon(4, 17, 34, weather.icon, weather.isDay);

  char t[8];
  snprintf(t, sizeof(t), "%d", tempInUnits(weather.tempC));
  int tw = 0;
  gfxLayer(GRAY_HI, [&] {
    setFontDigitsM();
    tw = textWidth(t);
    u8g2.drawStr(44, 46, t);
    drawDegree(44 + tw + 2, 18, 2);
  });
  gfxLayer(GRAY_MID, [&] { setFontBold(); u8g2.drawStr(44 + tw + 9, 28, unitsImperial ? "F" : "C"); });

  char cond[24];
  snprintf(cond, sizeof(cond), "%s", weather.cond);
  gfxLayer(GRAY_MID, [&] {
    setFontBody();
    fitText(cond, sizeof(cond), OLED_WIDTH - 46);
    u8g2.drawUTF8(44, 58, cond);
  });
  gfxLayer(GRAY_DIM, [&] { u8g2.drawHLine(4, 63, OLED_WIDTH - 8); });

  char hl[24];
  snprintf(hl, sizeof(hl), "H %d\xC2\xB0  L %d\xC2\xB0", tempInUnits(weather.hiC), tempInUnits(weather.loC));
  gfxLayer(GRAY_HI, [&] { setFontBody(); u8g2.drawUTF8(4, 76, hl); });
  if (weather.humidity <= 100) {
    char h[6];
    snprintf(h, sizeof(h), "%u%%", weather.humidity);
    gfxLayer(GRAY_MID, [&] { iconDrop(97, 69); });
    gfxLayer(GRAY_HI, [&] { setFontBody(); u8g2.drawStr(105, 76, h); });
  }

  char foot[48];
  if (updating) {
    snprintf(foot, sizeof(foot), "Updating...");
  } else {
    uint32_t mins = weatherAgeMinutes();
    char ago[12];
    if (mins == 0)      snprintf(ago, sizeof(ago), "just now");
    else if (mins < 60) snprintf(ago, sizeof(ago), "%lum ago", (unsigned long)mins);
    else                snprintf(ago, sizeof(ago), "%luh ago", (unsigned long)(mins / 60));
    if (weather.place[0]) snprintf(foot, sizeof(foot), "%s  %s", weather.place, ago);
    else                  snprintf(foot, sizeof(foot), "%s", ago);
  }
  gfxLayer(GRAY_MID, [&] {
    setFontTiny();
    fitText(foot, sizeof(foot), OLED_WIDTH - 8);
    drawCentered(87, foot);
  });
  drawPageDots();
}

static void renderSteps(const DateTime &now) {
  drawHeader("Steps", now);

  uint32_t pm = stepGoal ? (stepsToday * 1000UL) / stepGoal : 0;
  if (pm > 1000) pm = 1000;
  drawProgressRing(30, 52, 24, 5, (uint16_t)pm, GRAY_DIM, GRAY_HI);

  char pct[8];
  snprintf(pct, sizeof(pct), "%lu%%", (unsigned long)(pm / 10));
  gfxLayer(GRAY_MID, [&] { iconSteps(26, 39); });
  gfxLayer(GRAY_HI, [&] { setFontBold(); u8g2.drawStr(30 - textWidth(pct) / 2, 62, pct); });

  char cnt[12];
  fmtThousands(stepsToday, cnt, sizeof(cnt));
  gfxLayer(GRAY_HI, [&] { setFontBig(); u8g2.drawStr(62, 36, cnt); });

  char g[10], goal[16];
  fmtThousands(stepGoal, g, sizeof(g));
  snprintf(goal, sizeof(goal), "of %s", g);
  gfxLayer(GRAY_MID, [&] { setFontTiny(); u8g2.drawStr(62, 46, goal); });

  uint32_t cm = stepsToday * STEP_LENGTH_CM;
  char dist[16];
  if (unitsImperial) {
    uint32_t mi100 = cm / 1609UL;
    snprintf(dist, sizeof(dist), "%lu.%02lu mi", (unsigned long)(mi100 / 100), (unsigned long)(mi100 % 100));
  } else {
    uint32_t km100 = cm / 1000UL;
    snprintf(dist, sizeof(dist), "%lu.%02lu km", (unsigned long)(km100 / 100), (unsigned long)(km100 % 100));
  }
  char kcal[16];
  snprintf(kcal, sizeof(kcal), "%lu kcal", (unsigned long)(stepsToday * 4UL / 100UL));
  gfxLayer(GRAY_MID, [&] {
    setFontBody();
    u8g2.drawStr(62, 62, dist);
    u8g2.drawStr(62, 75, kcal);
  });

  if (stepsResetArmMs) {
    gfxLayer(GRAY_HI, [&] { setFontTiny(); drawCentered(88, "hold again to reset"); });
  } else if (stepsToday >= stepGoal) {
    gfxLayer(GRAY_HI, [&] { setFontTiny(); drawCentered(88, "goal reached!"); });
  }
  drawPageDots();
}

static void renderMusic(const DateTime &now) {
  drawHeader("Music", now);

  // Show which sources are connected as a small status line.
  const bool haPhone = bleConnected();
  const bool hasMac  = bleConnectedMac();
  if (!mediaKnown || !mediaTitle[0]) {
    gfxLayer(GRAY_DIM, [&] { iconNote(64, 42, 26); });
    gfxLayer(GRAY_MID, [&] {
      setFontBold();
      const char *msg;
      if (haPhone || hasMac) msg = "Nothing playing";
      else                   msg = "No source connected";
      drawCentered(76, msg);
    });
    if (hasMac && !haPhone) {
      gfxLayer(GRAY_DIM, [&] { setFontTiny(); drawCentered(86, "Mac connected (HID)"); });
    }
    drawPageDots();
    return;
  }

  gfxLayer(GRAY_HI, [&] { setFontMed(); drawMarquee(30, mediaTitle, titleScrollX, titleW); });
  gfxLayer(GRAY_MID, [&] { setFontBody(); drawMarquee(43, mediaArtist, artistScrollX, artistW); });

  const int cy = 62;
  gfxLayer(GRAY_DIM, [&] { u8g2.drawCircle(64, cy, 11); });
  gfxLayer(GRAY_HI, [&] {
    if (mediaIsPlaying) iconPause(64, cy, 9);
    else                iconPlay(65, cy, 10);
  });
  gfxLayer(GRAY_MID, [&] { iconNext(96, cy, 9); });
  // "hold" under each control, with an arrow for which button: ▲ top, ▼ bottom
  gfxLayer(GRAY_MID, [&] {
    setFontTiny();
    const int w = textWidth("hold");
    for (int i = 0; i < 2; i++) {
      const int cx = i == 0 ? 64 : 96;
      const int x = cx - (w + 7) / 2;   // 5 px arrow + 2 px gap + text
      for (int r = 0; r < 3; r++) {     // 3-row arrow, 1/3/5 px wide
        const int y = i == 0 ? 81 + r : 83 - r;
        u8g2.drawHLine(x + 2 - r, y, 2 * r + 1);
      }
      u8g2.drawStr(x + 7, 85, "hold");
    }
  });
  // Small source indicator: phone + Mac icons when both connected.
  if (hasMac) {
    gfxLayer(GRAY_DIM, [&] { setFontTiny(); u8g2.drawStr(2, 76, haPhone ? "ph+mac" : "mac"); });
  }
  drawPageDots();
}

// ---- Agenda -------------------------------------------------------------------------

static void fmtHm(uint32_t localEpoch, char *out, size_t n) {
  DateTime d(localEpoch);
  snprintf(out, n, "%02d:%02d", d.hour(), d.minute());
}

static void renderLegacyAgenda(const DateTime &now) {
  drawHeader("Agenda", now);
  const uint32_t nowS = clockEpochNow();
  const AgendaEvent *shown[2];
  int n = 0;
  for (uint8_t i = 0; i < agendaCount && n < 2; i++)
    if (agenda[i].end > nowS) shown[n++] = &agenda[i];

  if (!n) {
    gfxLayer(GRAY_DIM, [&] { iconCalendar(64, 40, 26); });
    const char *msg = !bleConnected() ? "Phone not connected"
                    : !agendaKnown    ? "Waiting for phone..."
                                      : "Nothing coming up";
    gfxLayer(GRAY_MID, [&] { setFontBold(); drawCentered(72, msg); });
    drawPageDots();
    return;
  }
  for (int k = 0; k < n; k++) {
    const AgendaEvent &e = *shown[k];
    const int y = 23 + k * 35;
    char when[24], rel[16] = "";
    if (e.allDay) {
      snprintf(when, sizeof(when), "All day");
    } else {
      char a[6], b[6];
      fmtHm(e.start, a, sizeof(a));
      fmtHm(e.end, b, sizeof(b));
      snprintf(when, sizeof(when), "%s-%s", a, b);
      if (e.start <= nowS) {
        snprintf(rel, sizeof(rel), "now");
      } else {
        const uint32_t mins = (e.start - nowS + 59) / 60;
        if (mins < 60)        snprintf(rel, sizeof(rel), "in %lu min", (unsigned long)mins);
        else if (mins < 1440) snprintf(rel, sizeof(rel), "in %luh", (unsigned long)(mins / 60));
        else                  snprintf(rel, sizeof(rel), "tomorrow");
      }
    }
    gfxLayer(GRAY_MID, [&] { setFontTiny(); u8g2.drawStr(3, y, when); });
    if (rel[0]) gfxLayer(GRAY_HI, [&] { setFontTiny(); drawRightAligned(OLED_WIDTH - 3, y, rel); });
    char title[sizeof(e.title)];
    snprintf(title, sizeof(title), "%s", e.title);
    gfxLayer(GRAY_HI, [&] {
      setFontBold();
      fitText(title, sizeof(title), OLED_WIDTH - 6);
      u8g2.drawUTF8(3, y + 11, title);
    });
    if (e.place[0]) {
      char place[sizeof(e.place)];
      snprintf(place, sizeof(place), "%s", e.place);
      gfxLayer(GRAY_MID, [&] {
        setFontTiny();
        fitText(place, sizeof(place), OLED_WIDTH - 6);
        u8g2.drawUTF8(3, y + 20, place);
      });
    }
  }
  drawPageDots();
}

static bool agendaHasCursor(uint8_t day) {
  const auto &w = agendaStore.days[day];
  return w.known && agendaCursor[day] >= w.offset && agendaCursor[day] < (uint32_t)w.offset + w.count;
}
static constexpr uint32_t AGENDA_RETRY_MS = 15000;
static void requestAgenda(bool force = false) {
  const uint16_t cursor = agendaBrowsing ? agendaCursor[agendaDay] : 65535;
  if (!bleConnected()) return;
  if (!force && agendaRequestedDay == agendaDay && agendaRequestedCursor == cursor && millis() - agendaRequestMs < AGENDA_RETRY_MS) return;
  agendaRequestedDay = agendaDay; agendaRequestedCursor = cursor; agendaRequestMs = millis();
  bleRequestAgenda(agendaDay, cursor, agendaBrowsing ? agendaSelected[agendaDay] : 0, agendaBrowsing ? agendaSelectedStart[agendaDay] : 0);
}
static void agendaSelect() {
  agendaRelocating[agendaDay] = false;
  if (agendaHasCursor(agendaDay)) {
    const auto &w = agendaStore.days[agendaDay];
    const auto &e = w.events[agendaCursor[agendaDay] - w.offset];
    agendaSelected[agendaDay] = e.identity; agendaSelectedStart[agendaDay] = e.start;
    bleRequestAgenda(agendaDay, agendaCursor[agendaDay], e.identity, e.start, false);
  } else { agendaSelected[agendaDay] = agendaSelectedStart[agendaDay] = 0; requestAgenda(true); }
}
static void renderAgenda(const DateTime &now) {
  if (!agendaBrowsing) agendaDay = 0;
  const uint8_t day = agendaDay;
  const auto &w = agendaStore.days[day];
  if (!agendaBrowsing && !w.known && !w.status && agendaKnown) { renderLegacyAgenda(now); return; }
  const uint32_t today = clockEpochNow() / 86400 * 86400;
  const bool current = w.known && w.date == today + day * 86400;
  const uint32_t nowUtc = clockEpochNow() - w.utcOffset;
  if (w.known && w.total && agendaVersion[day] != w.version) {
    bool found = false;
    for (int i = 0; i < w.count; ++i) if (w.events[i].identity == agendaSelected[day] && w.events[i].start == agendaSelectedStart[day]) {
      agendaCursor[day] = w.offset + i; found = true; break;
    }
    if (!found && agendaSelected[day] && agendaBrowsing) {
      if (!agendaRelocating[day] && bleConnected()) {
        agendaRelocating[day] = true;
        bleRequestAgenda(day, agendaCursor[day], agendaSelected[day], agendaSelectedStart[day]);
      } else { agendaRelocating[day] = false; agendaSelected[day] = agendaSelectedStart[day] = 0; }
    } else agendaRelocating[day] = false;
    if (!found && agendaCursor[day] == 65535) {
      agendaCursor[day] = w.offset;
      for (int i = 0; i < w.count; ++i) if (!w.events[i].allDay && w.events[i].end > nowUtc) { agendaCursor[day] = w.offset + i; break; }
    }
    if (agendaCursor[day] >= w.total) agendaCursor[day] = w.total - 1;
    agendaVersion[day] = w.version;
  }
  char text[48];
  snprintf(text, sizeof(text), "%s", day ? "Tomorrow" : "Today");
  drawHeader(agendaBrowsing ? text : "Agenda", now);
  if (!w.known || !w.total) {
    const char *msg = w.status == 1 ? "Calendar access needed" : w.status == 2 ? "Calendar sync failed" :
      !w.known ? (bleConnected() ? "Waiting for phone..." : "Connect phone to sync") : "No events this day";
    gfxLayer(GRAY_MID, [&] {
      setFontBold(); drawCentered(43, msg);
      setFontTiny();
      if (w.known) {
        snprintf(text, sizeof(text), "%s %02d/%02d", current ? (day ? "Tomorrow" : "Today") : "Cached", DateTime(w.date).day(), DateTime(w.date).month());
        drawCentered(65, text);
      } else drawCentered(65, day ? "Tomorrow" : "Today");
      drawCentered(85, agendaBrowsing ? "Hold top:change day" : "Hold top:browse");
    });
    if (!w.known && !w.status) requestAgenda();
    if (!agendaBrowsing) drawPageDots();
    return;
  }
  if (!agendaBrowsing) {
    gfxLayer(GRAY_MID, [&] {
      setFontTiny(); snprintf(text, sizeof(text), "%u events / %u all-day", w.total, w.allDayTotal);
      if (!current) snprintf(text, sizeof(text), "Cached %02d/%02d: %u events", DateTime(w.date).day(), DateTime(w.date).month(), w.total);
      fitText(text, sizeof(text), 124); u8g2.drawUTF8(2, 24, text);
    });
    int shown = 0;
    for (int i = 0; i < w.count && shown < 2; ++i) {
      const auto &e = w.events[i]; if (e.allDay || e.end <= nowUtc) continue;
      char time[6], title[48]; fmtHm(e.start + e.startOffset, time, sizeof(time)); snprintf(title, sizeof(title), "%s", e.title);
      int y = 40 + shown++ * 22;
      gfxLayer(GRAY_MID, [&] { setFontTiny(); u8g2.drawStr(2, y, e.start <= nowUtc ? "Now" : time); });
      gfxLayer(GRAY_HI, [&] { setFontBold(); fitText(title, sizeof(title), 95); u8g2.drawUTF8(32, y, title); });
    }
    if (!shown) gfxLayer(GRAY_MID, [&] { setFontTiny(); drawCentered(48, "No timed events left"); });
    gfxLayer(GRAY_MID, [&] {
      setFontTiny();
      drawCentered(83, w.status ? "Sync failed - cached" : !bleConnected() ? "Offline - cached" : "Hold top:browse full day");
    });
    drawPageDots(); return;
  }
  if (agendaRelocating[day] || !agendaHasCursor(day)) {
    gfxLayer(GRAY_MID, [&] { setFontBold(); drawCentered(45, bleConnected() ? "Loading events..." : "More events need phone"); });
    requestAgenda(); return;
  }
  const auto &e = w.events[agendaCursor[day] - w.offset];
  agendaSelected[day] = e.identity; agendaSelectedStart[day] = e.start;
  gfxLayer(GRAY_MID, [&] {
    setFontTiny(); char a[6], b[6]; fmtHm(e.start + e.startOffset, a, sizeof(a)); fmtHm(e.end + e.endOffset, b, sizeof(b));
    snprintf(text, sizeof(text), "%s", e.allDay ? "All day" : "");
    if (!e.allDay) snprintf(text, sizeof(text), "%s-%s %s", a, b, e.end <= nowUtc ? "finished" : e.start <= nowUtc ? "now" : "");
    u8g2.drawStr(2, 25, text);

  });
  gfxLayer(GRAY_HI, [&] { setFontBold(); drawWrapped(2, 39, 124, 12, e.title, 2); });
  gfxLayer(GRAY_MID, [&] {
    setFontTiny(); char place[32]; snprintf(place, sizeof(place), "%s", e.place); fitText(place, sizeof(place), 124); u8g2.drawUTF8(2, 65, place);
    snprintf(text, sizeof(text), "%02d/%02d %s %lum", DateTime(w.date).day(), DateTime(w.date).month(),
      w.status ? "failed/cache" : !bleConnected() ? "offline" : "updated",
      (unsigned long)(clockEpochNow() >= w.receivedAt ? (clockEpochNow() - w.receivedAt) / 60 : 0)); drawCentered(77, text);
    snprintf(text, sizeof(text), "Event %u of %u", agendaCursor[day] + 1, w.total); drawCentered(85, text);
    drawCentered(94, "Hold top:day btm:back");
  });
}
static void renderBrightness(const DateTime &now) {
  drawHeader("Brightness", now);
  char value[12]; snprintf(value, sizeof(value), "%u%%", brightnessPct);
  gfxLayer(GRAY_HI, [&] { setFontBig(); drawCentered(43, value); });
  gfxLayer(GRAY_DIM, [&] { u8g2.drawFrame(14, 51, 100, 7); });
  gfxLayer(GRAY_HI, [&] { if (brightnessPct) u8g2.drawBox(15, 52, brightnessPct * 98 / 100, 5); });
  gfxLayer(GRAY_MID, [&] {
    setFontTiny(); char label[32];
    snprintf(label, sizeof(label), "%s - %u%%", brightnessPeriodName(), brightnessEffectivePercent());
    drawCentered(72, label);
    drawCentered(83, batterySaverActive() ? "Battery saver cap" : clockInDndWindow() ? "Night brightness cap" : "Hold top:+5 bottom:-5");
  });
  drawPageDots();
}

// ---- Timer / stopwatch ---------------------------------------------------------------

static void fmtDuration(uint32_t ms, char *out, size_t n) {
  const uint32_t s = ms / 1000;
  if (s >= 3600) snprintf(out, n, "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
  else           snprintf(out, n, "%02lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static void renderTimer(const DateTime &now) {
  drawHeader("Timer", now);
  const TimerState st = timerState();
  const uint32_t total = timerTotalMs(), left = timerRemainingMs();
  const uint16_t pm = total ? (uint16_t)((uint64_t)left * 1000 / total) : 0;
  drawProgressRing(64, 47, 29, 4, st == TIMER_IDLE ? 1000 : pm, GRAY_DIM,
                   st == TIMER_PAUSED ? GRAY_MID : GRAY_HI);
  char t[12];
  fmtDuration(st == TIMER_IDLE ? total : left + 999, t, sizeof(t));  // round up: 0:00 only at the end
  gfxLayer(st == TIMER_PAUSED ? GRAY_MID : GRAY_HI, [&] { setFontBig(); drawCentered(53, t); });
  if (st == TIMER_PAUSED) gfxLayer(GRAY_MID, [&] { setFontTiny(); drawCentered(66, "paused"); });
  if (st == TIMER_IDLE)         drawHoldHints("start", "length");
  else if (st == TIMER_RUNNING) drawHoldHints("pause", "cancel");
  else                          drawHoldHints("resume", "cancel");
  drawPageDots();
}

static void renderStopwatch(const DateTime &now) {
  drawHeader("Stopwatch", now);
  const uint32_t ms = stopwatchMs();
  char t[12], tenth[4];
  fmtDuration(ms, t, sizeof(t));
  snprintf(tenth, sizeof(tenth), ".%lu", (unsigned long)(ms / 100 % 10));
  const bool hours = ms >= 3600000UL;
  gfxLayer(stopwatchRunning() || !ms ? GRAY_HI : GRAY_MID, [&] {
    setFontDigitsM();
    const int w = textWidth(t);
    setFontBig();
    const int tw = hours ? 0 : textWidth(tenth) + 1;
    const int x = (OLED_WIDTH - w - tw) / 2;
    setFontDigitsM();
    u8g2.drawStr(x, 58, t);
    if (!hours) {
      setFontBig();
      u8g2.drawStr(x + w + 1, 58, tenth);
    }
  });
  gfxLayer(GRAY_DIM, [&] { iconStopwatch(64, 21, 12); });
  if (stopwatchRunning()) drawHoldHints("stop", nullptr);
  else if (ms)            drawHoldHints("start", "reset");
  else                    drawHoldHints("start", nullptr);
  drawPageDots();
}

static void renderCamera(const DateTime &now) {
  drawHeader("Camera", now);
  gfxLayer(camState == CAM_SAVED ? GRAY_HI : GRAY_MID, [&] { iconCamera(64, 37, 36); });

  const char *status = "Hold to shoot";
  const char *hint = "hold to take a photo";
  if (!bleConnected()) {
    status = "Phone not connected";
    hint = "";
  } else {
    switch (camState) {
      case CAM_READY:     status = "Ready"; break;
      case CAM_BUSY:      status = "Taking photo..."; hint = ""; break;
      case CAM_SAVED:     status = "Saved!"; break;
      case CAM_NEED_USER: status = "Unlock your phone"; hint = "then tap the notification"; break;
      case CAM_CLOSED:    status = "Camera closed"; hint = "hold to open + shoot"; break;
      default:
        if (camOpenSentMs) status = "Opening camera...";
        break;
    }
  }
  gfxLayer(GRAY_HI, [&] { setFontBold(); drawCentered(68, status); });
  if (hint[0]) gfxLayer(GRAY_MID, [&] { setFontTiny(); drawCentered(81, hint); });
  drawPageDots();
}

static void renderFind(const DateTime &now) {
  drawHeader("Find phone", now);
  gfxLayer(GRAY_MID, [&] { iconPhone(64, 38, 26); });
  if (phoneRinging) gfxLayer(GRAY_HI, [&] { iconSoundWaves(64, 38, 26, animFrame); });
  if (phoneBatteryLevel >= 0) {
    char pb[24];
    snprintf(pb, sizeof(pb), "Phone battery %d%%%s", phoneBatteryLevel, phoneCharging ? " +" : "");
    gfxLayer(GRAY_MID, [&] { setFontTiny(); drawCentered(62, pb); });
  }

  const char *status, *hint;
  if (!bleConnected())     { status = "Phone not connected"; hint = ""; }
  else if (phoneRinging)   { status = "Ringing...";          hint = "hold to stop"; }
  else if (ringRequestMs)  { status = "Calling phone...";    hint = ""; }
  else                     { status = "Hold to ring";        hint = "rings even on silent"; }
  gfxLayer(GRAY_HI, [&] { setFontBold(); drawCentered(75, status); });
  if (hint[0]) gfxLayer(GRAY_MID, [&] { setFontTiny(); drawCentered(86, hint); });
  drawPageDots();
}

// ---- Overlays ---------------------------------------------------------------------

static void renderOta() {
  const uint32_t tot = otaTotal(), got = otaReceived();
  const int pct = tot ? (int)((uint64_t)got * 100 / tot) : 0;
  gfxLayer(GRAY_HI, [&] { setFontBold(); drawCentered(30, "Updating firmware"); });
  gfxLayer(GRAY_DIM, [&] { u8g2.drawFrame(14, 42, 100, 10); });
  if (pct) gfxLayer(GRAY_HI, [&] { u8g2.drawBox(16, 44, pct * 96 / 100, 6); });
  char t[24];
  if (got >= tot && tot) snprintf(t, sizeof(t), "Restarting...");
  else                   snprintf(t, sizeof(t), "%d%%  (%lu KB)", pct, (unsigned long)(tot / 1024));
  gfxLayer(GRAY_MID, [&] { setFontTiny(); drawCentered(66, t); });
  gfxLayer(GRAY_MID, [&] { setFontTiny(); drawCentered(84, "keep the phone close"); });
}

static void renderAlert() {
  if (alertKind == ALERT_TIMER) gfxLayer(GRAY_HI, [&] { iconHourglass(64, 26, 24); });
  else                          gfxLayer(GRAY_HI, [&] { iconFootprints(64, 24, 26); });
  gfxLayer(GRAY_HI, [&] { setFontBig(); drawCentered(60, alertTitle); });
  gfxLayer(GRAY_MID, [&] { setFontBody(); drawCentered(74, alertSub); });
  gfxLayer(GRAY_MID, [&] {
    setFontTiny();
    if (alertKind == ALERT_MOVE) {
      const uint32_t elapsed = millis() - alertStartMs;
      const uint32_t left = elapsed >= MOVE_ALERT_TIMEOUT_MS ? 0 : MOVE_ALERT_TIMEOUT_MS - elapsed;
      char hint[28]; snprintf(hint, sizeof(hint), "closes in %lus / press", (unsigned long)((left + 999) / 1000));
      drawCentered(88, hint);
    } else drawCentered(88, "press to close");
  });
}

static void dismissAlert() {
  alertShown = false;
  displayFlashStop(alertKind == ALERT_TIMER ? FLASH_TIMER : FLASH_MOVE);
  dirty = true;
}

static void renderCall() {
  char app[40];
  snprintf(app, sizeof(app), "%s call", callApp);
  gfxLayer(GRAY_MID, [&] {
    setFontTiny();
    fitText(app, sizeof(app), OLED_WIDTH - 4);
    drawCentered(9, app);
  });
  gfxLayer(GRAY_MID, [&] { iconPhone(64, 33, 22); });
  gfxLayer(GRAY_HI, [&] { iconSoundWaves(64, 33, 22, animFrame); });
  char name[sizeof(callName)];
  snprintf(name, sizeof(name), "%s", callName);
  gfxLayer(GRAY_HI, [&] {
    setFontBig();
    if (textWidth(name) > OLED_WIDTH - 4) setFontMed();  // long names: smaller before shorter
    fitText(name, sizeof(name), OLED_WIDTH - 4);
    drawCentered(68, name);
  });
  const char *hint = callDeclineMs ? "Declining..." : "hold bottom to decline";
  gfxLayer(GRAY_MID, [&] { setFontTiny(); drawCentered(86, hint); });
}

static void renderPopup() {
  const NotifEntry *e = notifGet(0);
  if (!e) {
    popupActive = false;
    return;
  }
  char app[32];
  snprintf(app, sizeof(app), "%s", e->app);
  gfxLayer(GRAY_DIM, [&] { u8g2.drawBox(0, 0, OLED_WIDTH, 14); });
  gfxLayer(GRAY_HI, [&] {
    iconBell(7, 7, 10);
    setFontBold();
    fitText(app, sizeof(app), OLED_WIDTH - 20);
    u8g2.drawUTF8(16, 10, app);
  });
  gfxLayer(GRAY_HI, [&] { setFontBody(); drawWrapped(3, 27, OLED_WIDTH - 6, 11, e->text, 6); });

  uint32_t el = millis() - popupStartMs;
  int w = el < NOTIFICATION_TIMEOUT_MS
              ? (int)(((uint32_t)OLED_WIDTH * (NOTIFICATION_TIMEOUT_MS - el)) / NOTIFICATION_TIMEOUT_MS)
              : 0;
  if (w > 0) gfxLayer(GRAY_MID, [&] { u8g2.drawBox(0, OLED_HEIGHT - 2, w, 2); });
}

static void renderToast() {
  setFontBody();
  int w = textWidth(toastText) + 12;
  if (w > OLED_WIDTH - 4) w = OLED_WIDTH - 4;
  const int x = (OLED_WIDTH - w) / 2;
  gfxLayer(GRAY_OFF, [&] { u8g2.drawRBox(x - 1, 72, w + 2, 18, 4); });
  gfxLayer(GRAY_DIM, [&] { u8g2.drawRBox(x, 73, w, 16, 4); });
  gfxLayer(GRAY_HI, [&] { setFontBody(); drawCentered(85, toastText); });
}

// =============================================================================
// Public API
// =============================================================================

static bool aodRefresh = true;
void markScreenDirty(bool refreshAod) { dirty = true; aodRefresh |= refreshAod; }
bool isScreenDirty() { return dirty; }

void renderCurrentScreen() {
  if (isDisplayOff()) return;

  if (isDisplayAOD()) {
    // Steps and background phone state must not turn AOD into a live display.
    // Media is event-driven: compare with the last rendered state so a track
    // change, pause or disconnect updates immediately, but duplicate packets
    // don't cause extra composition or panel traffic.
    // Consume ordinary dirty requests here to avoid a zero-delay loop, and
    // compose the newest state on the next minute or an explicit refresh.
    static int aodMinute = -1;
    static bool aodMediaPlaying = false;
    static char aodMediaTitle[sizeof(mediaTitle)] = {};
    DateTime t = clockNow();
    int m = t.hour() * 60 + t.minute();
    const bool mediaChanged = mediaIsPlaying != aodMediaPlaying || strcmp(mediaTitle, aodMediaTitle) != 0;
    const bool redraw = m != aodMinute || aodRefresh || mediaChanged;
    powerWakeWithin(clockMsToNextMinute());
    dirty = false;
    if (!redraw) return;
    aodMinute = m;
    aodRefresh = false;
    aodMediaPlaying = mediaIsPlaying;
    memcpy(aodMediaTitle, mediaTitle, sizeof(aodMediaTitle));
    DateTime now = clockNow();
    displayClear();
    renderAOD(now);
    displayFlush();
    return;
  }

  if (!dirty) return;
  dirty = false;

  DateTime now = clockNow();
  displayClear();
  if (otaActive()) {
    renderOta();
  } else if (callShown) {
    renderCall();
  } else if (alertShown) {
    renderAlert();
  } else if (popupActive) {
    renderPopup();
  } else {
    switch (currentPage) {
      case PAGE_CLOCK:   renderClock(now);   break;
      case PAGE_ALERTS:  renderAlerts(now);  break;
      case PAGE_AGENDA:  renderAgenda(now);  break;
      case PAGE_BRIGHTNESS: renderBrightness(now); break;
      case PAGE_TIMER:   renderTimer(now);   break;
      case PAGE_STOPWATCH: renderStopwatch(now); break;
      case PAGE_WEATHER: renderWeather(now); break;
      case PAGE_STEPS:   renderSteps(now);   break;
      case PAGE_MUSIC:   renderMusic(now);   break;
      case PAGE_CAMERA:  renderCamera(now);  break;
      case PAGE_FIND:    renderFind(now);    break;
      case PAGE_GAMES:   gamesRender(); if (!gamesIsOpen()) drawPageDots(); break;
      default:           renderClock(now);   break;
    }
  }
  if (toastUntilMs) renderToast();
  displayFlush();
}

// Time left until `startMs + periodMs`, for powerWakeWithin().
static uint32_t msLeft(uint32_t now, uint32_t startMs, uint32_t periodMs) {
  uint32_t el = now - startMs;
  return el >= periodMs ? 0 : periodMs - el;
}

// Faces with a seconds bar / hand redraw every second, the rest per minute.
static bool clockShowsSeconds() {
  return watchfaceStyle == WATCHFACE_DIGITAL || watchfaceStyle == WATCHFACE_CLASSIC;
}

void screenTick() {
  if (!callShown && !alertShown && !otaActive()) {
    if (pendingAlerts[0].pending || pendingAlerts[1].pending) {
      const int next = pendingAlerts[0].pending ? 0 : 1;
      PendingAlert pending = pendingAlerts[next]; pendingAlerts[next].pending = false;
      screenShowAlert(next == 0 ? ALERT_TIMER : ALERT_MOVE, pending.title, pending.sub);
    } else if (pendingNotification) {
      pendingNotification = false; screenShowNotification();
    }
  }
  // Showing a pending overlay can issue I2C commands before recording its
  // start time. Sample after dispatch so its age cannot underflow.
  const uint32_t now = millis();
  if (currentPage == PAGE_GAMES) {
    if (callShown || alertShown || popupActive || otaActive()) gamesPause();
    else if (!isDisplayAsleep()) gamesTick();
  }
  if (callActive && now - callStartMs >= CALL_TIMEOUT_MS) {  // CALL|0 never came
    callActive = false;
    screenEndCall();
  }
  if (alertShown) {
    const uint32_t timeout = alertKind == ALERT_MOVE ? MOVE_ALERT_TIMEOUT_MS : ALERT_TIMEOUT_MS;
    if (now - alertStartMs >= timeout) dismissAlert();
    else {
      powerWakeWithin(timeout - (now - alertStartMs));
      if (alertKind == ALERT_MOVE) {
        const uint32_t left = (timeout - (now - alertStartMs) + 999) / 1000;
        if (left != lastAlertSecond) { lastAlertSecond = left; dirty = true; }
        powerWakeWithin(1000 - (now - alertStartMs) % 1000);
      }
    }
  }
  if (navActive && now - navUpdatedMs >= NAV_STALE_MS) {  // Maps went quiet
    navActive = false;
    dirty = true;
  }
  brightnessTick(currentPage == PAGE_BRIGHTNESS && !callShown && !alertShown && !popupActive && !otaActive() && !isDisplayAsleep());
  if (isDisplayAsleep()) return;  // AOD refreshes itself once a minute

  if (alertShown) displayKeepAwake();
  if (otaActive()) {  // progress screen: stay on, redraw twice a second
    displayKeepAwake();
    if (now - lastFastMs >= 500) {
      lastFastMs = now;
      dirty = true;
    }
    powerWakeWithin(msLeft(now, lastFastMs, 500));
  }

  // Stopwatch tenths / timer seconds while their page is up.
  const bool overlay = callShown || alertShown || popupActive;
  if (alertsAwaitingRead && !overlay && !otaActive() && currentPage == PAGE_ALERTS) {
    const uint32_t dwell = DOUBLE_PRESS_MS + 1;
    if (now - alertsEnteredMs >= dwell) {
      notifMarkAllRead();
      alertsAwaitingRead = false;
    } else powerWakeWithin(msLeft(now, alertsEnteredMs, dwell));
  }
  if (!overlay && currentPage == PAGE_AGENDA && bleConnected()) {
    const auto &w = agendaStore.days[agendaDay];
    if ((!w.known && !w.status) || (agendaBrowsing && (agendaRelocating[agendaDay] || !agendaHasCursor(agendaDay)) && w.total)) {
      if (now - agendaRequestMs >= AGENDA_RETRY_MS) dirty = true;
      powerWakeWithin(msLeft(now, agendaRequestMs, AGENDA_RETRY_MS));
    }
  }
  if (!overlay && currentPage == PAGE_STOPWATCH && stopwatchRunning()) {
    if (now - lastFastMs >= 100) {
      lastFastMs = now;
      dirty = true;
    }
    powerWakeWithin(msLeft(now, lastFastMs, 100));
  } else if (!overlay && currentPage == PAGE_TIMER && timerState() == TIMER_RUNNING) {
    static uint32_t shownSec = 0;
    const uint32_t left = timerRemainingMs();
    if ((left + 999) / 1000 != shownSec) {
      shownSec = (left + 999) / 1000;
      dirty = true;
    }
    powerWakeWithin(left % 1000 + 1);
  }

  if (callShown) {  // ringing: stay bright, animate the waves
    displayKeepAwake();
    if (now - lastAnimMs >= ANIM_TICK_MS) dirty = true;
    powerWakeWithin(msLeft(now, lastAnimMs, ANIM_TICK_MS));
  }

  if (popupActive) {
    bool shaken = motionCheckForShake();
    if (now - popupStartMs >= NOTIFICATION_TIMEOUT_MS || shaken) {
      popupActive = false;
      displayFlashStop(FLASH_NOTIFICATION);
      if (shaken) notifMarkAllRead();
      dirty = true;
      displaySleepSoon();  // read and left alone: no extra bright clock time
    } else {
      displayKeepAwake();  // the popup's own timer decides when it's done
      if (now - lastPopupBarMs >= POPUP_BAR_TICK_MS) {
        lastPopupBarMs = now;
        dirty = true;
      }
      powerWakeWithin(msLeft(now, lastPopupBarMs, POPUP_BAR_TICK_MS));
    }
  }

  if (toastUntilMs && (int32_t)(now - toastUntilMs) >= 0) {
    toastUntilMs = 0;
    dirty = true;
  } else if (toastUntilMs) {
    powerWakeWithin(toastUntilMs - now);
  }

  // Clock faces with seconds redraw every second; other pages only when the
  // minute in their header changes. Sleep until that boundary.
  {
    DateTime t = clockNow();
    const bool everySecond = !popupActive && currentPage == PAGE_CLOCK && clockShowsSeconds();
    if (t.second() != lastSecond) {
      lastSecond = t.second();
      if (everySecond) dirty = true;
    }
    if (t.minute() != lastMinute) {
      lastMinute = t.minute();
      if (!popupActive) dirty = true;
    }
    powerWakeWithin(everySecond ? clockMsToNextSecond() : clockMsToNextMinute());
  }

  if (now - lastAnimMs >= ANIM_TICK_MS) {
    lastAnimMs = now;
    animFrame++;
    if (!popupActive && currentPage == PAGE_FIND && phoneRinging) dirty = true;
  }
  if (!popupActive && currentPage == PAGE_FIND && phoneRinging)
    powerWakeWithin(msLeft(now, lastAnimMs, ANIM_TICK_MS));

  if (!popupActive && currentPage == PAGE_MUSIC && (titleW > OLED_WIDTH - 4 || artistW > OLED_WIDTH - 4)) {
    if (now - lastScrollMs >= MARQUEE_TICK_MS) {
      lastScrollMs = now;
      if (titleW > OLED_WIDTH - 4) {
        titleScrollX += MARQUEE_STEP;
        if (titleScrollX >= (int16_t)(titleW + MARQUEE_GAP)) titleScrollX = 0;
      }
      if (artistW > OLED_WIDTH - 4) {
        artistScrollX += MARQUEE_STEP;
        if (artistScrollX >= (int16_t)(artistW + MARQUEE_GAP)) artistScrollX = 0;
      }
      dirty = true;
    }
    powerWakeWithin(msLeft(now, lastScrollMs, MARQUEE_TICK_MS));
  }

  // Expire short-lived page states.
  if (stepsResetArmMs && now - stepsResetArmMs >= STEPS_RESET_CONFIRM_MS) { stepsResetArmMs = 0; dirty = true; }
  if (syncRequestMs && now - syncRequestMs >= SYNC_REQUEST_TIMEOUT_MS)   { syncRequestMs = 0;   dirty = true; }
  if (camOpenSentMs && now - camOpenSentMs >= CAM_OPENING_MS)            { camOpenSentMs = 0;   dirty = true; }
  if (camState == CAM_SAVED && now - camStateMs >= CAM_SAVED_SHOW_MS)    { camState = CAM_READY; dirty = true; }
  if (ringRequestMs && (phoneRinging || now - ringRequestMs >= RING_REQUEST_MS)) { ringRequestMs = 0; dirty = true; }
  if (stepsResetArmMs)       powerWakeWithin(msLeft(now, stepsResetArmMs, STEPS_RESET_CONFIRM_MS));
  if (syncRequestMs)         powerWakeWithin(msLeft(now, syncRequestMs, SYNC_REQUEST_TIMEOUT_MS));
  if (camOpenSentMs)         powerWakeWithin(msLeft(now, camOpenSentMs, CAM_OPENING_MS));
  if (camState == CAM_SAVED) powerWakeWithin(msLeft(now, camStateMs, CAM_SAVED_SHOW_MS));
  if (ringRequestMs)         powerWakeWithin(msLeft(now, ringRequestMs, RING_REQUEST_MS));

  // Open the phone camera once the user has stayed on the camera page.
  if (camPageEnteredMs && currentPage == PAGE_CAMERA) {
    if (now - camPageEnteredMs >= CAM_DWELL_MS) {
      camPageEnteredMs = 0;
      if (bleConnected() && camState != CAM_READY) {
        bleSendCommand(CMD_OPEN_CAMERA);
        camOpenSentMs = now;
        camState = CAM_UNKNOWN;
        dirty = true;
      }
    } else {
      powerWakeWithin(msLeft(now, camPageEnteredMs, CAM_DWELL_MS));
    }
  }
}

static void gotoPage(Page p) {
  brightnessStopHold();
  dirty = true;
  if (p == currentPage) return;
  if (currentPage == PAGE_GAMES) gamesClose();
  if (currentPage == PAGE_AGENDA) agendaBrowsing = false;
  alertsAwaitingRead = false;
  currentPage = p;
  if (p == PAGE_AGENDA) { agendaDay = 0; requestAgenda(true); }
  stepsResetArmMs = 0;
  camPageEnteredMs = 0;
  if (p == PAGE_ALERTS) {
    alertsIndex = 0;
    alertsEnteredMs = millis();
    alertsAwaitingRead = true;
  } else if (p == PAGE_MUSIC) {
    titleScrollX = artistScrollX = 0;
    titleW = artistW = 0;
  } else if (p == PAGE_CAMERA) {
    camPageEnteredMs = millis();  // screenTick() opens the camera after the dwell
    if (camPageEnteredMs == 0) camPageEnteredMs = 1;
  }
}

static void actionTick() { motorVibrateDuration(60); }

static void pageAction() {
  switch (currentPage) {
    case PAGE_GAMES:
      gamesOpen();
      break;
    case PAGE_CLOCK:
      watchfaceStyle = (uint8_t)((watchfaceStyle + 1) % WATCHFACE_COUNT);
      nvsPersistAll();
      bleSendWatchface(watchfaceStyle);
      screenToast(WATCHFACE_NAMES[watchfaceStyle]);
      actionTick();
      break;

    case PAGE_ALERTS:
      if (notifCount() > 1) {
        alertsIndex = (uint8_t)((alertsIndex + 1) % notifCount());
        actionTick();
      }
      break;

    case PAGE_WEATHER:
      if (!bleConnected()) { screenToast("Phone not connected"); break; }
      bleSendCommand(CMD_SYNC_REQUEST);
      syncRequestMs = millis();
      actionTick();
      break;

    case PAGE_STEPS:
      if (stepsResetArmMs) {
        stepsResetArmMs = 0;
        resetStepsToday();
        screenToast("Steps reset");
      } else {
        stepsResetArmMs = millis();
      }
      actionTick();
      break;

    case PAGE_MUSIC:
      if (!bleConnectedAny()) { screenToast("No source connected"); break; }
      bleSendCommand(CMD_PLAY_PAUSE);
      mediaIsPlaying = !mediaIsPlaying;  // optimistic; the phone confirms
      actionTick();
      break;

    case PAGE_CAMERA:
      if (!bleConnected()) { screenToast("Phone not connected"); break; }
      bleSendCommand(CMD_SHUTTER);
      camState = CAM_BUSY;
      camStateMs = millis();
      actionTick();
      break;

    case PAGE_AGENDA:
      agendaBrowsing = true; agendaDay = 0;
      requestAgenda(true); dirty = true;
      break;
    case PAGE_BRIGHTNESS:
      brightnessStartHold(5);
      break;

    case PAGE_TIMER:
      timerStartPause();
      actionTick();
      break;

    case PAGE_STOPWATCH:
      stopwatchStartStop();
      lastFastMs = 0;
      actionTick();
      break;

    case PAGE_FIND:
      if (!bleConnected()) { screenToast("Phone not connected"); break; }
      if (phoneRinging || ringRequestMs) {
        bleSendCommand(CMD_STOP_RING);
        phoneRinging = false;
        ringRequestMs = 0;
      } else {
        bleSendCommand(CMD_RING_PHONE);
        ringRequestMs = millis();
      }
      actionTick();
      break;

    default:
      break;
  }
  dirty = true;
}

void handleButtonPress(ButtonEvent event) {
  if (event == BUTTON_NONE || otaActive()) return;
  brightnessStopHold();
  const bool wasAsleep = isDisplayAsleep();
  wakeDisplay();
  motionResetIdleTime();
  if (currentPage != PAGE_GAMES || !gamesIsOpen()) motionLearnViewPose();
  static const char *const names[] = {"", "top press", "top hold", "bottom press", "bottom hold",
                                      "both hold", "top double"};
  Serial.printf("[BTN] %s on page %d%s\n", names[event], (int)currentPage,
                wasAsleep ? " (wake only)" : "");
  if (event == BUTTON_BOTH_HOLD) {  // works even from sleep: it's for flashing
    gamesPause();
    powerStartUsbMode();
    bleOpenPairingWindow();
    screenToast("USB mode: 10 min");
    return;
  }
  if (wasAsleep) return;  // first press only wakes the screen

  if (callShown) {  // any press hides the call screen; a bottom hold also declines
    if (event == BUTTON_BOTTOM_HOLD && bleConnected()) {
      bleSendCommand(CMD_DECLINE_CALL);
      callDeclineMs = millis();
      screenToast("Declining...");
    }
    callShown = false;
    displayFlashStop(FLASH_CALL);
    dirty = true;
    if (event != BUTTON_TOP_DOUBLE) return;
  }

  if (alertShown) {  // any press closes the alert
    dismissAlert();
    if (event != BUTTON_TOP_DOUBLE) return;
  }

  if (popupActive && event != BUTTON_TOP_DOUBLE) {
    popupActive = false;
    displayFlashStop(FLASH_NOTIFICATION);
    notifMarkAllRead();
    dirty = true;
    return;
  }

  if (currentPage == PAGE_GAMES && gamesIsOpen()) {
    gamesHandleButton(event);
    return;
  }

  if (currentPage == PAGE_AGENDA && agendaBrowsing && event != BUTTON_TOP_DOUBLE) {
    auto &w = agendaStore.days[agendaDay];
    if (event == BUTTON_TOP_PRESS && w.total && agendaCursor[agendaDay] + 1 < w.total) { ++agendaCursor[agendaDay]; agendaSelect(); }
    else if (event == BUTTON_BOTTOM_PRESS && w.total && agendaCursor[agendaDay]) { --agendaCursor[agendaDay]; agendaSelect(); }
    else if (event == BUTTON_TOP_HOLD) { agendaDay ^= 1; requestAgenda(true); }
    else if (event == BUTTON_BOTTOM_HOLD) { agendaBrowsing = false; agendaDay = 0; requestAgenda(true); }
    dirty = true; return;
  }
  switch (event) {
    case BUTTON_TOP_PRESS:
      gotoPage((Page)((currentPage + 1) % PAGE_COUNT));
      break;
    case BUTTON_BOTTOM_PRESS:
      gotoPage((Page)((currentPage + PAGE_COUNT - 1) % PAGE_COUNT));
      break;
    case BUTTON_TOP_DOUBLE:  // home from anywhere (the first press already acted)
      popupActive = false;
      gotoPage(PAGE_CLOCK);
      break;
    case BUTTON_TOP_HOLD:
      pageAction();
      break;
    case BUTTON_BOTTOM_HOLD:
      if (currentPage == PAGE_BRIGHTNESS) { brightnessStartHold(-5); }
      else if (currentPage == PAGE_TIMER) {
        if (timerState() == TIMER_IDLE) timerNextPreset();
        else                            timerCancel();
        actionTick();
        dirty = true;
      } else if (currentPage == PAGE_STOPWATCH) {
        if (stopwatchRunning()) screenToast("Stop it first");
        else                    stopwatchReset();
        dirty = true;
      } else if (currentPage == PAGE_MUSIC) {
        if (bleConnectedAny()) {
          bleSendCommand(CMD_NEXT_TRACK);
          actionTick();
        } else {
          screenToast("No source connected");
        }
        dirty = true;
      } else {
        gotoPage(PAGE_CLOCK);
      }
      break;
    default:
      break;
  }
}

void screenShowCall() {
  brightnessStopHold();
  gamesPause();
  if (alertShown) {
    queueAlert(alertKind, alertTitle, alertSub);
    displayFlashStop(alertKind == ALERT_TIMER ? FLASH_TIMER : FLASH_MOVE);
    alertShown = false;
  }
  if (popupActive) { pendingNotification = true; popupActive = false; }
  wakeDisplay();
  motionCancelWristDown();
  callShown = true;
  callDeclineMs = 0;
  displayFlash(2, true, FLASH_CALL);
  dirty = true;
}

void screenEndCall() {
  displayFlashStop(FLASH_CALL);
  motorStop();
  if (callShown && !pendingAlerts[0].pending && !pendingAlerts[1].pending && !pendingNotification) displaySleepSoon();
  callShown = false;
  callDeclineMs = 0;
  dirty = true;
}

void screenShowAlert(AlertKind kind, const char *title, const char *sub) {
  brightnessStopHold();
  gamesPause();
  if (callShown || otaActive() || (alertShown && alertKind == ALERT_TIMER && kind == ALERT_MOVE)) {
    queueAlert(kind, title, sub); return;
  }
  if (alertShown && alertKind == ALERT_MOVE && kind == ALERT_TIMER) queueAlert(alertKind, alertTitle, alertSub);
  if (alertShown) displayFlashStop(alertKind == ALERT_TIMER ? FLASH_TIMER : FLASH_MOVE);
  if (popupActive) { pendingNotification = true; popupActive = false; }
  wakeDisplay();
  motionCancelWristDown();
  alertShown = true;
  alertKind = kind;
  alertStartMs = millis();
  lastAlertSecond = UINT32_MAX;
  snprintf(alertTitle, sizeof(alertTitle), "%s", title ? title : "");
  snprintf(alertSub, sizeof(alertSub), "%s", sub ? sub : "");
  displayFlash(3, kind == ALERT_TIMER, kind == ALERT_TIMER ? FLASH_TIMER : FLASH_MOVE);
  dirty = true;
}

void screenNavTurn() {
  wakeDisplay();
  motionCancelWristDown();
  if (!callShown && !alertShown) {
    popupActive = false;
    gotoPage(PAGE_CLOCK);
  }
  if (!callShown && !alertShown && !otaActive()) displayFlash(1, false, FLASH_NAVIGATION);
  dirty = true;
}

void screenOnFlick() {
  if (otaActive() || isDisplayAsleep()) return;
  if (callShown) {
    callShown = false;
    displayFlashStop(FLASH_CALL);
  } else if (alertShown) {
    dismissAlert();
  } else if (popupActive) {
    popupActive = false;
    displayFlashStop(FLASH_NOTIFICATION);
    notifMarkAllRead();
  } else if (currentPage == PAGE_MUSIC && bleConnectedAny()) {
    bleSendCommand(CMD_NEXT_TRACK);
    screenToast("Next track");
  } else {
    return;
  }
  Serial.println("[Motion] Flick");
  dirty = true;
}

void screenShowNotification() {
  brightnessStopHold();
  gamesPause();
  if (callShown || alertShown || otaActive()) { pendingNotification = true; return; }
  wakeDisplay();
  motionCancelWristDown();
  popupActive = true;
  popupStartMs = millis();
  lastPopupBarMs = 0;
  // Only a visible notification owns a pulse. Queued lower-priority messages
  // cannot flash over a call/timer/movement alert or an OTA progress screen.
  static uint32_t lastBuzzMs = 0;
  static bool buzzedOnce = false;
  if (!buzzedOnce || millis() - lastBuzzMs >= NOTIF_BUZZ_COOLDOWN_MS) {
    motorPulse(); displayFlash(2, false, FLASH_NOTIFICATION);
    lastBuzzMs = millis(); buzzedOnce = true;
  }
  dirty = true;
}

void screenToast(const char *msg) {
  snprintf(toastText, sizeof(toastText), "%s", msg ? msg : "");
  toastUntilMs = millis() + TOAST_MS;
  if (toastUntilMs == 0) toastUntilMs = 1;
  dirty = true;
}

void screenOnSleep() {
  brightnessStopHold();
  popupActive = false;
  toastUntilMs = 0;
  // Back to the clock for the next wake, unless a running timer or stopwatch
  // is what you'll want to see.
  const bool keep = (currentPage == PAGE_TIMER && timerState() != TIMER_IDLE) ||
                    (currentPage == PAGE_STOPWATCH && stopwatchRunning());
  if (currentPage != PAGE_CLOCK && !keep) gotoPage(PAGE_CLOCK);
  dirty = true;
}

bool screenWantsLongIdle() {
  return callShown || alertShown || currentPage == PAGE_CAMERA ||
         (currentPage == PAGE_GAMES && gamesIsOpen()) ||
         (currentPage == PAGE_FIND && phoneRinging);
}

void screenOnWeatherUpdated() {
  syncRequestMs = 0;
  dirty = true;
}
