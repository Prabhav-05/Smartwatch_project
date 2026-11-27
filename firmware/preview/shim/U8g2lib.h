#pragma once
// Host stand-in: the real U8g2 C library behind the C++ method names we use.
#include <cstdint>
#include <Arduino.h>
#include "clib/u8g2.h"
#ifndef U8X8_PIN_NONE
#define U8X8_PIN_NONE 255
#endif
extern uint8_t g_displayContrast;
extern uint32_t g_displayCommandMs;
class U8G2_SSD1327_MIDAS_128X128_F_HW_I2C {
 public:
  U8G2_SSD1327_MIDAS_128X128_F_HW_I2C(const u8g2_cb_t *rot, uint8_t) {
    u8g2_Setup_ssd1327_i2c_midas_128x128_f(&u8g2, rot, u8x8_byte_empty, u8x8_dummy_cb);
  }
  void begin() {}
  void initDisplay() {}
  void setBusClock(uint32_t) {}
  void enableUTF8Print() {}
  void sendBuffer() {}
  void setContrast(uint8_t value) { g_displayContrast = value; g_fakeMillis += g_displayCommandMs; }
  void setPowerSave(uint8_t) { g_fakeMillis += g_displayCommandMs; }
  void clearBuffer() { u8g2_ClearBuffer(&u8g2); }
  uint8_t *getBufferPtr() { return u8g2_GetBufferPtr(&u8g2); }
  uint8_t getBufferTileWidth() { return u8g2_GetBufferTileWidth(&u8g2); }
  uint8_t getBufferTileHeight() { return u8g2_GetBufferTileHeight(&u8g2); }
  void setFont(const uint8_t *f) { u8g2_SetFont(&u8g2, f); }
  void setFontMode(uint8_t m) { u8g2_SetFontMode(&u8g2, m); }
  void setDrawColor(uint8_t c) { u8g2_SetDrawColor(&u8g2, c); }
  u8g2_uint_t drawStr(u8g2_uint_t x, u8g2_uint_t y, const char *s) { return u8g2_DrawStr(&u8g2, x, y, s); }
  u8g2_uint_t drawUTF8(u8g2_uint_t x, u8g2_uint_t y, const char *s) { return u8g2_DrawUTF8(&u8g2, x, y, s); }
  u8g2_uint_t getUTF8Width(const char *s) { return u8g2_GetUTF8Width(&u8g2, s); }
  void drawPixel(u8g2_uint_t x, u8g2_uint_t y) { u8g2_DrawPixel(&u8g2, x, y); }
  void drawLine(u8g2_uint_t a, u8g2_uint_t b, u8g2_uint_t c, u8g2_uint_t d) { u8g2_DrawLine(&u8g2, a, b, c, d); }
  void drawHLine(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t w) { u8g2_DrawHLine(&u8g2, x, y, w); }
  void drawVLine(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t h) { u8g2_DrawVLine(&u8g2, x, y, h); }
  void drawBox(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t w, u8g2_uint_t h) { u8g2_DrawBox(&u8g2, x, y, w, h); }
  void drawFrame(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t w, u8g2_uint_t h) { u8g2_DrawFrame(&u8g2, x, y, w, h); }
  void drawRBox(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t w, u8g2_uint_t h, u8g2_uint_t r) { u8g2_DrawRBox(&u8g2, x, y, w, h, r); }
  void drawRFrame(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t w, u8g2_uint_t h, u8g2_uint_t r) { u8g2_DrawRFrame(&u8g2, x, y, w, h, r); }
  void drawCircle(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t r, uint8_t o = U8G2_DRAW_ALL) { u8g2_DrawCircle(&u8g2, x, y, r, o); }
  void drawDisc(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t r, uint8_t o = U8G2_DRAW_ALL) { u8g2_DrawDisc(&u8g2, x, y, r, o); }
  void drawFilledEllipse(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t rx, u8g2_uint_t ry, uint8_t o = U8G2_DRAW_ALL) { u8g2_DrawFilledEllipse(&u8g2, x, y, rx, ry, o); }
  void drawTriangle(int16_t a, int16_t b, int16_t c, int16_t d, int16_t e, int16_t f) { u8g2_DrawTriangle(&u8g2, a, b, c, d, e, f); }
  void drawXBM(u8g2_uint_t x, u8g2_uint_t y, u8g2_uint_t w, u8g2_uint_t h, const uint8_t *b) { u8g2_DrawXBM(&u8g2, x, y, w, h, b); }
  void setClipWindow(u8g2_uint_t a, u8g2_uint_t b, u8g2_uint_t c, u8g2_uint_t d) { u8g2_SetClipWindow(&u8g2, a, b, c, d); }
  void setMaxClipWindow() { u8g2_SetMaxClipWindow(&u8g2); }
  u8g2_t u8g2;
};
