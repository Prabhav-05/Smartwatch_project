#include "icons.h"
#include "config.h"
#include "display.h"
#include "gfx.h"
#include "protocol_parse.h"

// =============================================================================
// icons.cpp — vector icons (no bitmap assets, scale with the requested size)
// =============================================================================

// sin(x°) * 1000 for x = 0..90
static const int16_t SIN1000[91] = {
    0,   17,  35,  52,  70,  87,  105, 122, 139, 156, 174, 191, 208, 225, 242, 259,
    276, 292, 309, 326, 342, 358, 375, 391, 407, 423, 438, 454, 469, 485, 500, 515,
    530, 545, 559, 574, 588, 602, 616, 629, 643, 656, 669, 682, 695, 707, 719, 731,
    743, 755, 766, 777, 788, 799, 809, 819, 829, 839, 848, 857, 866, 875, 883, 891,
    899, 906, 914, 921, 927, 934, 940, 946, 951, 956, 961, 966, 970, 974, 978, 982,
    985, 988, 990, 993, 995, 996, 998, 999, 1000, 1000, 1000};

static int sin1000(int deg) {
  deg %= 360;
  if (deg < 0) deg += 360;
  if (deg <= 90) return SIN1000[deg];
  if (deg <= 180) return SIN1000[180 - deg];
  if (deg <= 270) return -SIN1000[deg - 180];
  return -SIN1000[360 - deg];
}

static int scaleRound(int r, int s1000) {
  int v = r * s1000;
  return (v >= 0 ? v + 500 : v - 500) / 1000;
}

void polarPoint(int cx, int cy, int r, int angleDeg, int &x, int &y) {
  x = cx + scaleRound(r, sin1000(angleDeg));
  y = cy - scaleRound(r, sin1000(angleDeg + 90));
}

// ---- Simple monochrome icons -------------------------------------------------

void iconBle(int x, int y) {
  u8g2.drawLine(x + 0, y + 6, x + 4, y + 2);
  u8g2.drawLine(x + 4, y + 2, x + 2, y + 0);
  u8g2.drawLine(x + 2, y + 0, x + 2, y + 8);
  u8g2.drawLine(x + 2, y + 8, x + 4, y + 6);
  u8g2.drawLine(x + 4, y + 6, x + 0, y + 2);
}

void iconBattery(int x, int y, int pct) {
  u8g2.drawFrame(x, y, 11, 6);
  u8g2.drawBox(x + 11, y + 2, 1, 2);
  if (pct < 0) return;
  if (pct > 100) pct = 100;
  int w = (9 * pct + 50) / 100;
  if (w > 0) u8g2.drawBox(x + 1, y + 1, w, 4);
}

void iconPhoneSmall(int x, int y) {
  u8g2.drawRFrame(x, y, 5, 8, 1);
  u8g2.drawPixel(x + 2, y + 6);
}

void iconWatchSmall(int x, int y) {
  u8g2.drawBox(x + 2, y, 3, 2);       // strap
  u8g2.drawFrame(x, y + 2, 7, 5);     // case
  u8g2.drawPixel(x + 7, y + 4);       // crown
  u8g2.drawBox(x + 2, y + 7, 3, 2);   // strap
}

void iconBolt(int x, int y) {
  u8g2.drawLine(x + 3, y, x + 1, y + 3);
  u8g2.drawHLine(x + 1, y + 3, 4);
  u8g2.drawLine(x + 4, y + 3, x + 2, y + 6);
  u8g2.drawPixel(x + 2, y + 1);
}

void iconBell(int cx, int cy, int s) {
  int r = s / 3;
  if (r < 2) r = 2;
  int unit = s / 12;
  if (unit < 1) unit = 1;
  int domeCy = cy - s / 6;
  int side = s / 3;
  u8g2.drawDisc(cx, domeCy, r);
  u8g2.drawBox(cx - r, domeCy, 2 * r + 1, side);
  u8g2.drawBox(cx - r - unit, domeCy + side, 2 * (r + unit) + 1, unit);  // flared rim
  u8g2.drawDisc(cx, domeCy + side + 2 * unit, unit);                     // clapper
  u8g2.drawBox(cx - unit / 2, domeCy - r - unit, unit, unit + 1);        // top knob
}

// Two footprints, pixel-exact (shapes drawn from circles merged into a blob
// at this size). XBM: LSB = leftmost pixel, 2 bytes per 9-px row.
static const uint8_t STEPS_XBM[] = {
    0x06, 0x00,  // .XX......
    0x0F, 0x00,  // XXXX.....
    0xCF, 0x00,  // XXXX..XX.
    0xEF, 0x01,  // XXXX.XXXX
    0xE6, 0x01,  // .XX..XXXX
    0xE0, 0x01,  // .....XXXX
    0xC6, 0x00,  // .XX...XX.
    0x06, 0x00,  // .XX......
    0xC0, 0x00,  // ......XX.
    0xC0, 0x00,  // ......XX.
};

void iconSteps(int x, int y) {
  u8g2.drawXBM(x, y, 9, 10, STEPS_XBM);
}

void iconNote(int cx, int cy, int s) {
  int rx = s / 5;
  int ry = s / 7;
  if (rx < 2) rx = 2;
  if (ry < 1) ry = 1;
  int headCx = cx - rx;
  int headCy = cy + s / 3;
  u8g2.drawFilledEllipse(headCx, headCy, rx, ry);
  int stemX = headCx + rx;
  int top = cy - s / 2;
  u8g2.drawVLine(stemX, top, headCy - top + 1);
  if (s >= 16) u8g2.drawVLine(stemX - 1, top, headCy - top + 1);
  u8g2.drawLine(stemX, top, stemX + s / 4, top + s / 4);
  u8g2.drawLine(stemX, top + 1, stemX + s / 4, top + s / 4 + 1);
}

void iconCamera(int cx, int cy, int s) {
  int bw = s;
  int bh = s * 2 / 3;
  int x0 = cx - bw / 2;
  int y0 = cy - bh / 2 + s / 12;
  u8g2.drawRFrame(x0, y0, bw, bh, 3);
  u8g2.drawRFrame(x0 + 1, y0 + 1, bw - 2, bh - 2, 2);
  u8g2.drawBox(cx - s / 6, y0 - s / 10, s / 3, s / 10 + 1);  // viewfinder bump
  int lensR = s / 5;
  u8g2.drawCircle(cx, y0 + bh / 2, lensR);
  u8g2.drawCircle(cx, y0 + bh / 2, lensR - 1);
  u8g2.drawDisc(cx, y0 + bh / 2, s / 12 > 1 ? s / 12 : 1);
  u8g2.drawDisc(x0 + bw - s / 7, y0 + s / 8, s / 20 > 1 ? s / 20 : 1);  // flash
}

static int phoneWidth(int s) { return s * 11 / 20; }

void iconPhone(int cx, int cy, int s) {
  int w = phoneWidth(s);
  int x0 = cx - w / 2;
  int y0 = cy - s / 2;
  u8g2.drawRFrame(x0, y0, w, s, 3);
  u8g2.drawRFrame(x0 + 1, y0 + 1, w - 2, s - 2, 2);
  u8g2.drawHLine(cx - w / 6, y0 + 3, w / 3 > 1 ? w / 3 : 1);  // earpiece
  u8g2.drawDisc(cx, y0 + s - 4, 1);                           // home dot
}

void iconSoundWaves(int cx, int cy, int s, uint8_t frame) {
  int w = phoneWidth(s);
  int shown = frame % 4;  // 0..3 arcs, grows outward then resets
  for (int i = 0; i < shown; i++) {
    int r = 4 + i * 4;
    u8g2.drawCircle(cx + w / 2 + 1, cy, r, U8G2_DRAW_UPPER_RIGHT | U8G2_DRAW_LOWER_RIGHT);
    u8g2.drawCircle(cx - w / 2 - 1, cy, r, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_LOWER_LEFT);
  }
}

void iconDrop(int x, int y) {
  u8g2.drawTriangle(x + 2, y, x, y + 4, x + 5, y + 4);
  u8g2.drawDisc(x + 2, y + 4, 2);
}

void iconCheck(int cx, int cy, int s) {
  int ax = cx - s / 2, ay = cy;
  int bx = cx - s / 6, by = cy + s / 3;
  int qx = cx + s / 2, qy = cy - s / 3;
  for (int d = 0; d < 2; d++) {
    u8g2.drawLine(ax, ay + d, bx, by + d);
    u8g2.drawLine(bx, by + d, qx, qy + d);
  }
}

void iconPlay(int cx, int cy, int s) {
  u8g2.drawTriangle(cx - s / 3, cy - s / 2, cx - s / 3, cy + s / 2, cx + s / 2, cy);
}

void iconPause(int cx, int cy, int s) {
  int bw = s / 3 > 1 ? s / 3 : 2;
  u8g2.drawBox(cx - s / 2, cy - s / 2, bw, s + 1);
  u8g2.drawBox(cx + s / 2 - bw + 1, cy - s / 2, bw, s + 1);
}

void iconNext(int cx, int cy, int s) {
  u8g2.drawTriangle(cx - s / 2, cy - s / 2, cx - s / 2, cy + s / 2, cx + s / 4, cy);
  int bw = s / 6 > 2 ? s / 6 : 2;
  u8g2.drawBox(cx + s / 4, cy - s / 2, bw, s + 1);
}

void drawDegree(int x, int y, int r) {
  u8g2.drawCircle(x + r, y + r, r);
}

// ---- Weather icons -----------------------------------------------------------
// Designed on a 16x16 grid and scaled by s/16.
#define S(v) ((v) * s / 16)

static void sunShape(int cx, int cy, int r, int rayIn, int rayOut) {
  u8g2.drawDisc(cx, cy, r);
  for (int a = 0; a < 360; a += 45) {
    int x1, y1, x2, y2;
    polarPoint(cx, cy, rayIn, a, x1, y1);
    polarPoint(cx, cy, rayOut, a, x2, y2);
    u8g2.drawLine(x1, y1, x2, y2);
  }
}

static void moonShape(int cx, int cy, int r) {
  u8g2.drawDisc(cx, cy, r);
  u8g2.setDrawColor(0);
  u8g2.drawDisc(cx + r / 2 + 1, cy - r / 2, r * 3 / 4 + 1);
  u8g2.setDrawColor(1);
}

static void cloudShape(int x, int y, int s, int grow) {
  u8g2.drawDisc(x + S(5), y + S(10), S(3) + grow);
  u8g2.drawDisc(x + S(9), y + S(7), S(4) + grow);
  u8g2.drawDisc(x + S(12), y + S(10), S(3) + grow);
  u8g2.drawBox(x + S(5), y + S(10), S(7) + 1, S(3) + 1 + grow);
}

void drawWeatherIcon(int x, int y, int s, uint8_t icon, bool isDay) {
  const int t = (s >= 24) ? 2 : 1;  // line thickness for details

  switch (icon) {
    case WX_CLEAR:
      gfxLayer(GRAY_HI, [&] {
        if (isDay) sunShape(x + S(8), y + S(8), S(3), S(5), S(7));
        else       moonShape(x + S(8), y + S(8), S(5));
      });
      return;

    case WX_PARTLY:
      gfxLayer(GRAY_HI, [&] {
        if (isDay) sunShape(x + S(6), y + S(6), S(2), S(4), S(5));
        else       moonShape(x + S(6), y + S(6), S(3));
      });
      gfxLayer(GRAY_OFF, [&] { cloudShape(x + S(1), y + S(2), s, 1); });  // outline gap
      gfxLayer(GRAY_MID, [&] { cloudShape(x + S(1), y + S(2), s, 0); });
      return;

    case WX_FOG:
      gfxLayer(GRAY_MID, [&] {
        const int rows[4][3] = {{4, 2, 14}, {7, 1, 12}, {10, 4, 15}, {13, 2, 11}};
        for (auto &r : rows)
          u8g2.drawBox(x + S(r[1]), y + S(r[0]), S(r[2]) - S(r[1]) + 1, t);
      });
      return;

    case WX_DRIZZLE:
    case WX_RAIN:
    case WX_SNOW:
    case WX_THUNDER:
      gfxLayer(GRAY_MID, [&] { cloudShape(x, y - S(2), s, 0); });
      gfxLayer(GRAY_HI, [&] {
        const int xs[3] = {S(5), S(9), S(13)};
        for (int i = 0; i < 3; i++) {
          int px = x + xs[i];
          int py = y + S(13) + (i == 1 ? S(1) : 0);
          if (icon == WX_DRIZZLE) {
            u8g2.drawBox(px, py, t, t);
          } else if (icon == WX_RAIN) {
            for (int d = 0; d < t; d++)
              u8g2.drawLine(px + d, y + S(12), px + d - S(2), y + S(15));
          } else if (icon == WX_SNOW) {
            int r = S(1) > 0 ? S(1) : 1;
            u8g2.drawHLine(px - r, py, 2 * r + 1);
            u8g2.drawVLine(px, py - r, 2 * r + 1);
          }
        }
        if (icon == WX_THUNDER) {
          for (int d = 0; d < t; d++) {
            u8g2.drawLine(x + S(10) + d, y + S(8), x + S(7) + d, y + S(12));
            u8g2.drawLine(x + S(7) + d, y + S(12), x + S(10) + d, y + S(12));
            u8g2.drawLine(x + S(10) + d, y + S(12), x + S(7) + d, y + S(16));
          }
        }
      });
      return;

    case WX_CLOUDY:
    default:
      gfxLayer(GRAY_MID, [&] { cloudShape(x, y + S(1), s, 0); });
      return;
  }
}

#undef S

void drawProgressRing(int cx, int cy, int r, int thickness, uint16_t permille,
                      uint8_t trackGray, uint8_t arcGray) {
  gfxLayer(trackGray, [&] {
    u8g2.drawDisc(cx, cy, r);
    u8g2.setDrawColor(0);
    u8g2.drawDisc(cx, cy, r - thickness);
    u8g2.setDrawColor(1);
  });
  if (permille == 0) return;
  if (permille > 1000) permille = 1000;
  int endDeg = (int)((360UL * permille) / 1000UL);
  gfxLayer(arcGray, [&] {
    for (int d = 0; d <= endDeg; d++) {
      int x1, y1, x2, y2;
      polarPoint(cx, cy, r - thickness + 1, d, x1, y1);
      polarPoint(cx, cy, r, d, x2, y2);
      u8g2.drawLine(x1, y1, x2, y2);
    }
  });
}

// ---- Timer / calendar / navigation icons -------------------------------------------

void iconStopwatch(int cx, int cy, int s) {
  const int r = s / 2;
  u8g2.drawCircle(cx, cy, r);
  if (s >= 16) u8g2.drawCircle(cx, cy, r - 1);
  u8g2.drawBox(cx - 2, cy - r - 3, 5, 2);     // crown
  u8g2.drawVLine(cx, cy - r - 1, 1);
  int x, y;
  polarPoint(cx, cy, r - 3, 40, x, y);        // hand
  u8g2.drawLine(cx, cy, x, y);
  u8g2.drawDisc(cx, cy, 1);
}

void iconHourglass(int cx, int cy, int s) {
  const int w = s * 2 / 3, top = cy - s / 2, bot = cy + s / 2;
  u8g2.drawHLine(cx - w / 2, top, w);
  u8g2.drawHLine(cx - w / 2, bot, w);
  u8g2.drawLine(cx - w / 2 + 1, top + 1, cx, cy);
  u8g2.drawLine(cx + w / 2 - 1, top + 1, cx, cy);
  u8g2.drawLine(cx - w / 2 + 1, bot - 1, cx, cy);
  u8g2.drawLine(cx + w / 2 - 1, bot - 1, cx, cy);
  u8g2.drawTriangle(cx - w / 4, bot - 1, cx + w / 4, bot - 1, cx, cy + s / 5);  // sand
}

void iconFootprints(int cx, int cy, int s) {
  const int rx = s / 7 + 1, ry = s / 4;
  for (int k = 0; k < 2; k++) {
    const int fx = cx + (k ? s / 5 : -s / 5), fy = cy + (k ? -s / 6 : s / 6);
    u8g2.drawFilledEllipse(fx, fy - ry / 3, rx, ry);              // sole
    u8g2.drawFilledEllipse(fx, fy + ry + 2, rx - 1, ry / 3 + 1);  // heel
  }
}

void iconCalendar(int cx, int cy, int s) {
  const int h = s * 4 / 5, x0 = cx - s / 2, y0 = cy - h / 2;
  u8g2.drawRFrame(x0, y0, s, h, 2);
  u8g2.drawBox(x0, y0, s, h / 4 + 1);        // header band
  u8g2.drawVLine(x0 + s / 4, y0 - 2, 3);     // rings
  u8g2.drawVLine(x0 + s * 3 / 4, y0 - 2, 3);
  for (int r = 0; r < 2; r++)
    for (int c = 0; c < 3; c++)
      u8g2.drawBox(x0 + 3 + c * (s - 6) / 3, y0 + h / 4 + 3 + r * (h / 3), 2, 2);
}

static void thickSeg(int x1, int y1, int x2, int y2) {
  for (int d = -1; d <= 1; d++) {
    u8g2.drawLine(x1 + d, y1, x2 + d, y2);
    u8g2.drawLine(x1, y1 + d, x2, y2 + d);
  }
}

static void arrowHead(int x, int y, int deg, int len) {
  int x1, y1, x2, y2;
  polarPoint(x, y, len, deg + 180 - 30, x1, y1);
  polarPoint(x, y, len, deg + 180 + 30, x2, y2);
  u8g2.drawTriangle(x, y, x1, y1, x2, y2);
}

// A shaft up from the bottom, then a leg at `deg` (0 = straight on, 90 = right).
static void turnArrow(int cx, int cy, int s, int deg) {
  const int by = cy + s / 2, my = cy + s / 8;
  thickSeg(cx, by, cx, my);
  int ex, ey, tx, ty;
  polarPoint(cx, my, s / 2 - s / 6, deg, ex, ey);
  polarPoint(cx, my, s / 2 + s / 12, deg, tx, ty);
  thickSeg(cx, my, ex, ey);
  arrowHead(tx, ty, deg, s / 3);
}

void iconTurn(int cx, int cy, int s, uint8_t turn) {
  switch (turn) {
    case TURN_SLIGHT_LEFT:  turnArrow(cx, cy, s, -45);  break;
    case TURN_LEFT:         turnArrow(cx, cy, s, -90);  break;
    case TURN_SHARP_LEFT:   turnArrow(cx, cy, s, -135); break;
    case TURN_SLIGHT_RIGHT: turnArrow(cx, cy, s, 45);   break;
    case TURN_RIGHT:        turnArrow(cx, cy, s, 90);   break;
    case TURN_SHARP_RIGHT:  turnArrow(cx, cy, s, 135);  break;
    case TURN_UTURN_LEFT:
    case TURN_UTURN_RIGHT: {
      const int dir = turn == TURN_UTURN_LEFT ? -1 : 1;
      const int r = s / 5, top = cy - s / 6;
      const int upX = cx - dir * r, downX = cx + dir * r;
      thickSeg(upX, cy + s / 2, upX, top);
      for (int k = -1; k <= 1; k++) u8g2.drawCircle(cx, top, r + k, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
      thickSeg(downX, top, downX, cy + s / 6);
      arrowHead(downX, cy + s / 3, 180, s / 3);
      break;
    }
    case TURN_ROUNDABOUT: {
      const int r = s / 4, ry = cy - s / 10;
      thickSeg(cx, cy + s / 2, cx, ry + r);
      u8g2.drawCircle(cx, ry, r);
      u8g2.drawCircle(cx, ry, r - 1);
      int ex, ey, tx, ty;
      polarPoint(cx, ry, r, 45, ex, ey);
      polarPoint(cx, ry, r + s / 4, 45, tx, ty);
      thickSeg(ex, ey, tx, ty);
      arrowHead(tx, ty, 45, s / 4);
      break;
    }
    case TURN_ARRIVE: {
      const int r = s / 4, py = cy - s / 6;
      u8g2.drawCircle(cx, py, r);
      u8g2.drawCircle(cx, py, r - 1);
      u8g2.drawDisc(cx, py, r / 3);
      u8g2.drawLine(cx - r + 1, py + r / 2, cx, cy + s / 2);
      u8g2.drawLine(cx + r - 1, py + r / 2, cx, cy + s / 2);
      break;
    }
    case TURN_STRAIGHT:
    default:
      thickSeg(cx, cy + s / 2, cx, cy - s / 2 + s / 4);
      arrowHead(cx, cy - s / 2, 0, s / 3);
      break;
  }
}
