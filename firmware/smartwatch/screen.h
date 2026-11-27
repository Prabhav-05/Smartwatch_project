#pragma once
#include <stdint.h>
#include "button.h"

// =============================================================================
// screen.h — pages, navigation and rendering
// =============================================================================
// Pages form a carousel with dots at the bottom:
//   CLOCK → ALERTS → WEATHER → STEPS → MUSIC → CAMERA → FIND PHONE → CLOCK
//
// Buttons (two, on the 3 o'clock side):
//   top press     → next page
//   bottom press  → previous page
//   bottom hold   → back to the clock (on MUSIC: next track)
//   top hold      → the page's action:
//                     CLOCK   next watchface      ALERTS  next notification
//                     WEATHER ask phone to update STEPS   reset (hold twice)
//                     MUSIC   play / pause        CAMERA  take photo
//                     FIND    ring / stop ringing the phone
//   While a notification popup is showing, any press dismisses it.
//   While the screen is asleep (AOD/off), the first press only wakes it.
// The watch returns to the clock whenever the display drops into AOD.

enum Page : uint8_t {
  PAGE_CLOCK,      // shows directions instead while Maps navigates
  PAGE_ALERTS,
  PAGE_AGENDA,
  PAGE_WEATHER,
  PAGE_STEPS,
  PAGE_MUSIC,
  PAGE_TIMER,
  PAGE_STOPWATCH,
  PAGE_CAMERA,
  PAGE_FIND,
  PAGE_GAMES,
  PAGE_BRIGHTNESS, // last page: bottom from Clock
  PAGE_COUNT
};

extern Page currentPage;

// Render if anything changed (no-op otherwise). Call every loop().
void renderCurrentScreen();
// Background data waits for the next AOD minute. Force only for state entry,
// panel recovery or an explicit face change.
void markScreenDirty(bool refreshAod = false);
bool isScreenDirty();

// Timers: popup timeout, clock seconds, animations. Call every loop().
void screenTick();

void handleButtonPress(ButtonEvent event);

// Show the newest notification as a popup (wakes the display).
void screenShowNotification();

// Incoming call (callName/callApp in phone_data.h): full-screen until it ends
// or a press hides it; holding the bottom button declines it.
void screenShowCall();
void screenEndCall();

// Full-screen alert (timer done, time to move): wakes and flashes the screen
// until a press, a flick or ALERT_TIMEOUT_MS.
enum AlertKind : uint8_t { ALERT_TIMER, ALERT_MOVE };
void screenShowAlert(AlertKind kind, const char *title, const char *sub);

// A new Maps maneuver arrived (navText): wake and show it.
void screenNavTurn();

// Wrist flick (motion): dismiss what's on top, or next track on the music page.
void screenOnFlick();

// Short message at the bottom of the screen for ~1.6 s.
void screenToast(const char *msg);

// Display is entering AOD: drop the popup and return to the clock.
void screenOnSleep();

// True on pages that should stay awake longer (camera, phone ringing).
bool screenWantsLongIdle();

// New weather arrived from the phone.
void screenOnWeatherUpdated();
