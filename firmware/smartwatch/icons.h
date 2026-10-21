#pragma once
#include <stdint.h>

// =============================================================================
// icons.h — small vector icons drawn with U8g2 primitives
// =============================================================================
// The plain icon functions draw into the current U8g2 canvas, so call them
// inside a gfxLayer(...). drawWeatherIcon() and drawProgressRing() are
// multi-tone and manage their own layers — call them outside a layer.

// angleDeg: 0 = 12 o'clock, clockwise.
void polarPoint(int cx, int cy, int r, int angleDeg, int &x, int &y);

void iconBle(int x, int y);                 // 5x9 Bluetooth rune, top-left x,y
void iconBattery(int x, int y, int pct);    // 12x6 outline + fill
void iconPhoneSmall(int x, int y);          // 5x8 phone, top-left x,y
void iconWatchSmall(int x, int y);          // 8x9 watch, top-left x,y
void iconBolt(int x, int y);                // 5x7 charging bolt, top-left x,y
void iconBell(int cx, int cy, int s);       // s = height in px (8..24)
void iconSteps(int x, int y);               // 9x10 pair of footprints
void iconNote(int cx, int cy, int s);       // music note, s = height
void iconCamera(int cx, int cy, int s);     // s = body width
void iconPhone(int cx, int cy, int s);      // s = height
void iconSoundWaves(int cx, int cy, int s, uint8_t frame);  // around a phone
void iconDrop(int x, int y);                // 5x7 humidity drop
void iconCheck(int cx, int cy, int s);      // check mark
void iconPlay(int cx, int cy, int s);
void iconPause(int cx, int cy, int s);
void iconNext(int cx, int cy, int s);
void iconStopwatch(int cx, int cy, int s);  // s = dial diameter
void iconHourglass(int cx, int cy, int s);  // s = height
void iconFootprints(int cx, int cy, int s); // s = height, a pair of shoe prints
void iconCalendar(int cx, int cy, int s);   // s = width
void iconTurn(int cx, int cy, int s, uint8_t turn);  // NavTurn arrow in an s×s box
void drawDegree(int x, int y, int r);       // degree ring, top-left x,y

// Weather icon in an s×s box at (x,y); icon is a WeatherIcon id.
void drawWeatherIcon(int x, int y, int s, uint8_t icon, bool isDay);

// Thick ring with a clockwise progress arc from 12 o'clock.
void drawProgressRing(int cx, int cy, int r, int thickness, uint16_t permille,
                      uint8_t trackGray, uint8_t arcGray);
