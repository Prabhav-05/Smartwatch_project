#include "gfx.h"
#include "config.h"
#include "display.h"

#include <Arduino.h>
#include <Wire.h>
#include <string.h>

// =============================================================================
// gfx.cpp — grayscale compositor + direct SSD1327 row pushes
// =============================================================================
// Panel addressing (taken from U8g2's SSD1327 MIDAS driver, which this panel
// is known to work with): column address counts byte columns (2 pixels each,
// 0..63), row address counts pixel rows (0..127), horizontal increment. In
// every data byte the high nibble is the left pixel, the low nibble the right.

#define GFX_ROW_BYTES   (OLED_WIDTH / 2)
#define GFX_BAND_ROWS   4                          // diff granularity
#define GFX_BAND_BYTES  (GFX_BAND_ROWS * GFX_ROW_BYTES)
#define GFX_I2C_CHUNK   120                        // Wire buffer is 128 bytes
#define GFX_CANVAS_MAX  2048                       // 128x128 / 8

static uint8_t frame[GFX_ROW_BYTES * OLED_HEIGHT];  // what we want on screen
static uint8_t shown[GFX_ROW_BYTES * OLED_HEIGHT];  // what the panel holds
static bool    shownValid = false;
// A missing or unpowered panel makes every transfer time out (tens of ms
// each). After a failure, skip pushes until this time instead of stalling.
static uint32_t panelRetryAtMs = 0;
#define GFX_PANEL_RETRY_MS 5000

// Black/white fallback (only used if the canvas self-test fails).
static bool    grayOk = false;
static uint8_t mono[GFX_CANVAS_MAX];
static size_t  canvasBytes = 0;
static int     canvasStride = 0;

// ---- Self-test: confirm U8g2's canvas is "vertical, top bit = LSB" ----------
static bool canvasLayoutIsVertical() {
  if (u8g2.getBufferTileWidth() * 8 != OLED_WIDTH) return false;
  if (u8g2.getBufferTileHeight() * 8 < OLED_HEIGHT) return false;
  u8g2.clearBuffer();
  u8g2.setDrawColor(1);
  u8g2.drawPixel(3, 10);
  const uint8_t *buf = u8g2.getBufferPtr();
  bool ok = (buf[1 * OLED_WIDTH + 3] == (1 << 2));
  for (size_t i = 0; ok && i < canvasBytes; i++) {
    if (i != (size_t)(1 * OLED_WIDTH + 3) && buf[i] != 0) ok = false;
  }
  u8g2.clearBuffer();
  return ok;
}

void gfxInit() {
  canvasStride = u8g2.getBufferTileWidth() * 8;
  canvasBytes  = (size_t)canvasStride * u8g2.getBufferTileHeight();
  if (canvasBytes > GFX_CANVAS_MAX) canvasBytes = GFX_CANVAS_MAX;
  grayOk = canvasLayoutIsVertical();
  Serial.printf("[GFX] %s rendering\n", grayOk ? "4-bit grayscale" : "black/white fallback");
  gfxClear();
  memset(mono, 0, sizeof(mono));
  shownValid = false;
}

bool gfxIsGrayscale() { return grayOk; }
void gfxInvalidate()  { shownValid = false; }
bool gfxPanelFailing() { return panelRetryAtMs != 0; }
void gfxPanelReset()   { panelRetryAtMs = 0; shownValid = false; }

void gfxClear() {
  memset(frame, 0, sizeof(frame));
  memset(mono, 0, sizeof(mono));
}

void gfxLayerBegin() {
  u8g2.clearBuffer();
  u8g2.setDrawColor(1);
}

void gfxLayerEnd(uint8_t gray) {
  const uint8_t *buf = u8g2.getBufferPtr();

  if (!grayOk) {
    // Fallback: anything drawn at a visible level is "on", GRAY_OFF erases.
    for (size_t i = 0; i < canvasBytes; i++) {
      if (gray) mono[i] |= buf[i];
      else      mono[i] &= (uint8_t)~buf[i];
    }
    return;
  }

  gray &= 0x0F;
  const uint8_t hi = (uint8_t)(gray << 4);
  for (int ty = 0; ty < OLED_HEIGHT / 8; ty++) {
    const uint8_t *col = buf + ty * canvasStride;
    uint8_t *rowBase = frame + (ty * 8) * GFX_ROW_BYTES;
    for (int x = 0; x < OLED_WIDTH; x++) {
      uint8_t bits = col[x];
      if (!bits) continue;
      uint8_t *p = rowBase + (x >> 1);
      const bool right = (x & 1);
      for (int bit = 0; bit < 8; bit++, p += GFX_ROW_BYTES) {
        if (!(bits & (1 << bit))) continue;
        if (right) *p = (uint8_t)((*p & 0xF0) | gray);
        else       *p = (uint8_t)((*p & 0x0F) | hi);
      }
    }
  }
}

void gfxLayerEndOutline(uint8_t gray) {
  if (!grayOk) {  // black/white fallback: just draw it solid
    gfxLayerEnd(gray);
    return;
  }
  const uint8_t *buf = u8g2.getBufferPtr();
  auto lit = [&](int x, int y) -> bool {
    if (x < 0 || x >= OLED_WIDTH || y < 0 || y >= OLED_HEIGHT) return false;
    return (buf[(y >> 3) * canvasStride + x] >> (y & 7)) & 1;
  };
  gray &= 0x0F;
  for (int y = 0; y < OLED_HEIGHT; y++) {
    uint8_t *row = frame + y * GFX_ROW_BYTES;
    for (int x = 0; x < OLED_WIDTH; x++) {
      if (!lit(x, y)) continue;
      if (lit(x - 1, y) && lit(x + 1, y) && lit(x, y - 1) && lit(x, y + 1)) continue;  // interior
      uint8_t &p = row[x >> 1];
      if (x & 1) p = (uint8_t)((p & 0xF0) | gray);
      else       p = (uint8_t)((p & 0x0F) | (gray << 4));
    }
  }
}

// ---- Raw SSD1327 transfers ---------------------------------------------------
static bool oledCommand(const uint8_t *cmds, size_t n) {
  Wire.beginTransmission(OLED_ADDR);
  Wire.write((uint8_t)0x00);  // control byte: command stream
  Wire.write(cmds, n);
  return Wire.endTransmission() == 0;
}

static bool pushRows(int y0, int y1) {
  const uint8_t window[6] = {
      0x15, 0x00, (uint8_t)(GFX_ROW_BYTES - 1),  // column range (byte columns)
      0x75, (uint8_t)y0, (uint8_t)y1};           // row range
  if (!oledCommand(window, sizeof(window))) return false;

  const uint8_t *p = frame + (size_t)y0 * GFX_ROW_BYTES;
  size_t left = (size_t)(y1 - y0 + 1) * GFX_ROW_BYTES;
  bool ok = true;
  while (left) {
    size_t n = left > GFX_I2C_CHUNK ? GFX_I2C_CHUNK : left;
    Wire.beginTransmission(OLED_ADDR);
    Wire.write((uint8_t)0x40);  // control byte: data stream
    Wire.write(p, n);
    if (Wire.endTransmission() != 0) ok = false;
    p += n;
    left -= n;
  }
  return ok;
}

void gfxPanelInvert(bool on) {
  const uint8_t cmd = on ? 0xA7 : 0xA4;  // SSD1327 inverse / normal display
  oledCommand(&cmd, 1);
}

void gfxFlush() {
  if (!grayOk) {
    memcpy(u8g2.getBufferPtr(), mono, canvasBytes);
    u8g2.sendBuffer();
    return;
  }

  if (panelRetryAtMs && (int32_t)(millis() - panelRetryAtMs) < 0) return;

  Wire.setClock(OLED_I2C_HZ);
  const int bands = OLED_HEIGHT / GFX_BAND_ROWS;
  int runStart = -1;
  bool ok = true;
  for (int b = 0; b <= bands && ok; b++) {
    bool changed = false;
    if (b < bands) {
      size_t off = (size_t)b * GFX_BAND_BYTES;
      changed = !shownValid || memcmp(frame + off, shown + off, GFX_BAND_BYTES) != 0;
    }
    if (changed) {
      if (runStart < 0) runStart = b;
    } else if (runStart >= 0) {
      if (!pushRows(runStart * GFX_BAND_ROWS, b * GFX_BAND_ROWS - 1)) ok = false;  // stop: the bus is failing
      runStart = -1;
    }
  }
  memcpy(shown, frame, sizeof(frame));
  // A failed I2C transfer may have left garbage on the panel: resend everything
  // next time instead of trusting the diff.
  shownValid = ok;
  if (!ok && !panelRetryAtMs) Serial.println("[GFX] Panel not answering on I2C - retrying every 5 s");
  panelRetryAtMs = ok ? 0 : (millis() + GFX_PANEL_RETRY_MS) | 1;
}
