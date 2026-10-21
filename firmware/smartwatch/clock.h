#pragma once
#include <RTClib.h>   // only for the DateTime type (the DS3231 itself is optional)
#include <stdint.h>

// =============================================================================
// clock.h — wall-clock time
// =============================================================================
// The phone is the time source (TIME| over BLE on every connect + every 6 h).
// Between syncs the ESP32 keeps time on its own: awake it counts the 40 MHz
// crystal, in light and deep sleep the RTC timer (calibrated against the
// crystal), so it drifts a few seconds a day and the next phone sync fixes
// it. The system time survives deep sleep. A DS3231 is no longer required;
// with USE_DS3231 set (config.h) one found at boot is used as a backup, so the
// time survives a full power loss.
//
// Time is stored as "local epoch" (seconds since 1970 in local time), so a
// DateTime built from it shows local fields directly.

void clockSetup();                         // call after Wire.begin()
DateTime clockNow();                       // current local time
uint32_t clockEpochNow();                  // the same as seconds (for timestamps)
bool clockValid();                         // false until synced (or restored from a DS3231)
bool clockSetLocal(long long localEpoch);  // from the phone; true if the clock moved
bool clockHasRtc();                        // DS3231 detected

// Milliseconds until the next wall-clock second / minute begins (a few ms
// past it), so a redraw can sleep until exactly then.
uint32_t clockMsToNextSecond();
uint32_t clockMsToNextMinute();

// Inside the app's DND window right now (false if DND is off or unset). The
// phone blocks notifications then; the watch keeps the panel off and may deep
// sleep.
bool clockInDndWindow();
