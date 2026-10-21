#pragma once
#include <stdint.h>

// =============================================================================
// weather.h — wttr.in weather fetch + cache
// =============================================================================
// Fetches current temperature and condition from wttr.in (plain HTTP, no TLS).
// Location from config.h (WEATHER_LAT / WEATHER_LON) — passed as coordinates
// to http://wttr.in/<lat>,<lon>?format=j1.
//
// Cache: cachedTemp (string, e.g. "34") + cachedCondition (e.g. "Sunny")
// Updated every WEATHER_REFRESH_MS. On failure: old cache is kept.
// Includes retry logic for transient ESP32 DNS failures after fresh WiFi connect.

extern char     cachedTemp[16];       // temperature string e.g. "27.3"
extern char     cachedCondition[32];  // human-readable condition
extern uint32_t weatherLastFetchMs;   // millis() of last successful fetch

// One-shot request for an immediate fetch on the next scheduler pass. Set by
// the BLE WEATHER| handler after a location update; consumed by tickWeather().
extern bool     weatherForceRefresh;

// Call after WiFi is connected to immediately fetch
void fetchWeather();

// Call every loop() — fires fetchWeather() when the interval elapsed OR a
// one-shot force request is pending.
void tickWeather();

// Request an immediate fetch on the next tickWeather() (clears itself).
void requestWeatherRefreshNow();
