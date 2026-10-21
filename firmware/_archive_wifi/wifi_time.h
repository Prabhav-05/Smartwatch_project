#pragma once
#include <stdint.h>

// =============================================================================
// wifi_time.h — WiFi connection + NTP sync + DS3231 correction
// =============================================================================
// Connects to WiFi, queries NTP, writes corrected time into DS3231, disconnects.
// The DS3231 remains the authoritative time source while WiFi is off.
//
// Sync on boot + every NTP_SYNC_INTERVAL_MS thereafter (defined in config.h).

void wifiTimeSetup();

// Call every loop — fires the sync when interval has elapsed
void tickWifiTime();

// Force an immediate sync (used to piggyback before a weather fetch)
void syncNow();

// Returns true while a WiFi-dependent operation is in progress
bool wifiIsBusy();
