#pragma once
#include <stdint.h>

// =============================================================================
// battery.h — watch battery monitor (LiPo via the 2:1 divider on D1)
// =============================================================================
// Publishes watchBatteryPct / watchCharging (config.h), reports changes to the
// phone, raises low-battery alerts and drives the automatic battery saver.
//
// Charging is a best guess: the XIAO ESP32C3 has no charge-status pin, so the
// watch treats "a USB host is attached" or "battery voltage clearly rising"
// as charging.

void batterySetup();
void batteryTick();          // call every loop(); samples on its own schedule

// True below BATTERY_SAVER_ON_PCT while not charging: AOD off, short screen-on.
bool batterySaverActive();

// Last smoothed battery voltage in mV (-1 if unknown) — for logs / debugging.
int batteryMillivolts();

// A computer (USB host) is attached right now.
bool batteryUsbHostPresent();
// One line with the raw D1 reading, for the bench (serial 'b').
void batteryPrintDiagnostics();
