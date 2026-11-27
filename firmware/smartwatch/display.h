#pragma once
#include <U8g2lib.h>
#include <Wire.h>
#include <stdint.h>

// =============================================================================
// display.h — OLED setup, fonts, text helpers, auto-dim / AOD state machine
// =============================================================================
// The panel is a 128x96 GoldenMorning OLED on an SSD1327 controller. U8g2's
// MIDAS 128x128 constructor supplies the required scan mapping. Overriding
// its multiplex count to 96 clips the image on this module. Drawing happens on U8g2's
// canvas and gfx.cpp turns it into 4-bit grayscale. Keep all drawing within
// y = 0–95 — rows below that don't exist on the glass.
extern U8G2_SSD1327_MIDAS_128X128_F_HW_I2C u8g2;

void displaySetup();
bool displayHealthy();
uint8_t displayCurrentContrast();

// Recompute the current state's contrast without waking a sleeping screen.
void applyBrightness();

void displayClear();   // start a frame (clears the grayscale frame)
void displayFlush();   // send changed rows to the panel
uint32_t displayRenderCount(); // composition/flush attempts, including unchanged frames

// --- Fonts -------------------------------------------------------------------
void setFontDigitsXL();  // logisoso42 digits (stacked bold face)
void setFontDigitsL();   // logisoso38 digits (main clock)
void setFontDigitsM();   // logisoso28 digits (temperature)
void setFontBig();       // helvB14
void setFontMed();       // helvB10
void setFontBold();      // helvB08 (titles, labels)
void setFontBody();      // helvR08 (message text)
void setFontTiny();      // 5x7 (hints, small status)

// --- Text helpers (draw on the U8g2 canvas; wrap calls in gfxLayer) ----------
int  textWidth(const char *s);
void drawCentered(int y, const char *s);
void drawRightAligned(int xRight, int y, const char *s);
// Trim `buf` in place (UTF-8 safe) so it fits in maxW pixels, adding "..".
void fitText(char *buf, size_t bufSize, int maxW);
// Word-wrap within maxW pixels; the last allowed line gets ".." if text is
// cut. Returns the number of lines drawn.
uint8_t drawWrapped(int x, int y, int maxW, int lineH, const char *s, uint8_t maxLines);

// --- Auto-dim / AOD ----------------------------------------------------------
// Call wakeDisplay() on any user activity (button press, notification, wrist
// raise). Call tickDisplayDim() every loop() pass.
void wakeDisplay();
void tickDisplayDim();
void displayKeepAwake();  // stay bright (e.g. while a popup is open)
void displaySleepSoon();  // skip the rest of the bright phase
void displaySleepNow();   // straight to AOD / off (after a movement wake)
// Sparse border/contrast pulses in place of vibration, capped by quiet mode.
// `repeat` pulses every FLASH_REPEAT_MS until displayFlashStop()
// (a ringing call, a finished timer). Only while the screen is awake.
enum DisplayAlertOwner : uint8_t {
  FLASH_NONE, FLASH_NOTIFICATION, FLASH_NAVIGATION, FLASH_MOVE, FLASH_TIMER, FLASH_CALL
};
void displayFlash(uint8_t pulses, bool repeat = false, DisplayAlertOwner owner = FLASH_NOTIFICATION);
// An owner-specific stop cannot cancel another alert's pulse.
void displayFlashStop(DisplayAlertOwner owner = FLASH_NONE);
bool displayFlashActive();
DisplayAlertOwner displayFlashOwner();
void displayPowerOff();   // panel off before deep sleep
bool isDisplayAsleep();  // AOD or off — a button press only wakes
bool isDisplayDim();
bool isDisplayAOD();
bool isDisplayOff();     // panel powered down (AOD off, saver, night, lying still)
int8_t getAodShiftX();
int8_t getAodShiftY();
// Milliseconds spent bright / dim / AOD / off since boot (power stats).
void displayGetStateMs(uint32_t out[4]);
