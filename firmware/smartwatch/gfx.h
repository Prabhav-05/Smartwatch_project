#pragma once
#include <stdint.h>

// =============================================================================
// gfx.h — 4-bit grayscale rendering on top of U8g2
// =============================================================================
// U8g2 only draws in black/white, but the SSD1327 shows 16 gray levels. We keep
// using U8g2 for every drawing call and font, and composite in layers:
//
//   gfxClear();
//   gfxLayer(GRAY_DIM, [&] { u8g2.drawHLine(0, 12, 128); });   // dim chrome
//   gfxLayer(GRAY_HI,  [&] { u8g2.drawStr(10, 40, "10:42"); }); // bright text
//   gfxFlush();
//
// Each layer clears U8g2's 1-bit canvas, runs the drawing code, then copies
// every lit pixel into a 4-bit frame at the given gray level (a later layer
// overwrites an earlier one; GRAY_OFF cuts holes). gfxFlush() then sends only
// the rows that changed since the last flush straight to the SSD1327.
//
// If the canvas layout ever doesn't match what this code expects, gfxInit()
// detects it and everything falls back to plain black/white rendering through
// u8g2.sendBuffer(), so the watch still works.

void gfxInit();        // call once, after u8g2.begin()
void gfxClear();       // clear the 4-bit frame
void gfxLayerBegin();  // clear U8g2's 1-bit canvas
void gfxLayerEnd(uint8_t gray);  // merge the canvas into the frame
// Like gfxLayerEnd, but only the outline of what was drawn (pixels with an
// unlit neighbour). Hollow digits light ~70% fewer pixels: less burn-in and
// less OLED current in AOD.
void gfxLayerEndOutline(uint8_t gray);
void gfxFlush();       // push changed rows to the panel
void gfxInvalidate();  // force the next flush to resend every row
bool gfxPanelFailing();  // the last push failed; pushes are backing off
void gfxPanelReset();    // panel re-initialized: resend everything now
void gfxPanelInvert(bool on);  // whole panel inverted (screen flash)
bool gfxIsGrayscale(); // false when running in the black/white fallback

template <typename F>
inline void gfxLayer(uint8_t gray, F draw) {
  gfxLayerBegin();
  draw();
  gfxLayerEnd(gray);
}

template <typename F>
inline void gfxOutlineLayer(uint8_t gray, F draw) {
  gfxLayerBegin();
  draw();
  gfxLayerEndOutline(gray);
}
