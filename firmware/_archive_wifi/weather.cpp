#include "weather.h"
#include "config.h"
#include "wifi_time.h"
#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <NimBLEDevice.h>
#include <stdio.h>
#include <string.h>

// =============================================================================
// weather.cpp — wttr.in plain HTTP fetch (reliable on ESP32C3)
// =============================================================================
// Switched from Open-Meteo HTTPS: chunked TLS streams caused ArduinoJson to
// read 0 bytes via getStream(). wttr.in supports plain HTTP (no TLS hang),
// returns a real Content-Length, and needs no API key.
//
// Uses WEATHER_LAT / WEATHER_LON from config.h — wttr.in accepts coordinates
// directly (http://wttr.in/<lat>,<lon>?format=j1).
//
// API response path:
//   wttr.in supports format=%t|%C which returns a plain text string
//   like "+34°C|Sunny" — we parse this directly to avoid ArduinoJson.
//
// NOTE: ESP32 HTTPClient's DNS resolver (hostByName()) intermittently fails
// right after a fresh WiFi connection, returning error code -1. This is a
// well-known, widely-reported ESP32 Arduino-core issue. The fix is a simple
// retry with a short delay.
// =============================================================================

char cachedTemp[16] = {0};
char cachedCondition[32] = {0};
uint32_t weatherLastFetchMs = 0;
bool     weatherForceRefresh = false;

void requestWeatherRefreshNow() { weatherForceRefresh = true; }

// Max HTTP GET attempts (handles transient ESP32 DNS failures after WiFi
// connect)
#define WEATHER_MAX_RETRIES 3
#define WEATHER_RETRY_DELAY_MS 1500

void fetchWeather() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[Weather] WiFi not connected, skipping fetch");
    return;
  }

  // Build URL from config.h coordinates — use plain text format %t|%C.
  // Always request metric (&m) so cachedTemp is always in °C. The display
  // layer (convertTemp in screen.cpp) handles °C→°F conversion when
  // unitsImperial is set. Previously we passed &u for imperial, which made
  // wttr.in return °F, and then convertTemp() applied C→F *again* — doubling
  // the conversion (e.g. 27°C → 81°F → displayed as 210°F).
  char url[128];
  snprintf(url, sizeof(url), "http://wttr.in/%.4f,%.4f?format=%%t|%%C&m",
           (double)weatherLat, (double)weatherLon);

  // Retry loop — ESP32 DNS resolver can fail transiently right after WiFi
  // connects (error -1). A second attempt 1-2 s later typically succeeds.
  int code = 0;
  HTTPClient http;
  for (int attempt = 1; attempt <= WEATHER_MAX_RETRIES; attempt++) {
    http.begin(url);
    http.setTimeout(8000);
    http.addHeader("User-Agent", "ESP32-Smartwatch/1.0");
    code = http.GET();

    if (code == HTTP_CODE_OK)
      break; // success

    Serial.printf("[Weather] Attempt %d/%d failed (code %d)\n", attempt,
                  WEATHER_MAX_RETRIES, code);
    http.end();

    if (attempt < WEATHER_MAX_RETRIES) {
      delay(WEATHER_RETRY_DELAY_MS);
    }
  }

  if (code != HTTP_CODE_OK) {
    Serial.println("[Weather] All retries exhausted — keeping cached values");
    return;
  }

  String payload = http.getString();
  http.end();

  payload.trim();
  if (payload.length() == 0) {
    Serial.println("[Weather] Empty response — keeping cached values");
    return;
  }

  // Parse e.g. "+17°C|Patchy rain nearby"
  int pipeIdx = payload.indexOf('|');
  if (pipeIdx > 0) {
    String tempPart = payload.substring(0, pipeIdx);
    String condPart = payload.substring(pipeIdx + 1);

    // Extract just numbers and minus sign from temperature
    String cleanedTemp = "";
    for (int i = 0; i < tempPart.length(); i++) {
      char c = tempPart[i];
      if ((c >= '0' && c <= '9') || c == '-') {
        cleanedTemp += c;
      }
    }
    
    condPart.trim();
    if (cleanedTemp.length() > 0 && condPart.length() > 0) {
      strncpy(cachedTemp, cleanedTemp.c_str(), sizeof(cachedTemp) - 1);
      strncpy(cachedCondition, condPart.c_str(), sizeof(cachedCondition) - 1);
      cachedTemp[sizeof(cachedTemp) - 1] = '\0';
      cachedCondition[sizeof(cachedCondition) - 1] = '\0';
    } else {
      Serial.println("[Weather] Failed to parse fields — keeping cached values");
      return;
    }
  } else {
    Serial.println("[Weather] Unrecognized format — keeping cached values");
    return;
  }

  weatherLastFetchMs = millis();
  Serial.printf("[Weather] %s C, %s\n", cachedTemp, cachedCondition);

  // Stop advertising BEFORE disconnecting WiFi so no new BLE connection
  // can race with the lwIP teardown (ESP32-C3 coexistence requirement).
  // This does NOT drop existing BLE connections — only prevents new ones.
  NimBLEDevice::stopAdvertising();

  WiFi.disconnect(true);
  // DO NOT call WiFi.mode(WIFI_OFF) here! On ESP32-C3, WiFi and Bluetooth
  // share the same radio (PHY). Setting WIFI_OFF completely powers down the 
  // radio hardware, silently killing the BLE peripheral. 
  // Disconnecting is enough to save power while keeping BLE alive.
  Serial.println("[WiFi] Disconnected after weather fetch (BLE remains active)");

  // Resume advertising so the phone can reconnect if needed
  NimBLEDevice::startAdvertising();
}

void tickWeather() {
  // A one-shot force request (e.g. BLE WEATHER| location update) overrides the
  // interval gate. Consume it here so it fires exactly once.
  bool forced = weatherForceRefresh;
  weatherForceRefresh = false;

  bool firstFetch = (weatherLastFetchMs == 0);
  // On first run, boot sync has already fetched; fetchWeather() was called
  // from setup() via wifiTimeSetup() → fetchWeather() call chain, so we only
  // trigger the periodic refresh here (unless explicitly forced).
  if (firstFetch && !forced)
    return;

  if (forced || (millis() - weatherLastFetchMs) >= WEATHER_REFRESH_MS) {
    // Stop BLE advertising BEFORE touching WiFi to prevent the ip4_route
    // assertion crash (ESP32-C3 shared radio coexistence requirement).
    NimBLEDevice::stopAdvertising();

    // Re-enable WiFi before fetching
    WiFi.mode(WIFI_STA);
    if (WiFi.status() != WL_CONNECTED) {
      WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
      uint32_t start = millis();
      while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
        delay(200);
      }
    }

    if (WiFi.status() == WL_CONNECTED) {
      fetchWeather();
      // fetchWeather() handles WiFi disconnect + advertising restart internally
    } else {
      Serial.println("[Weather] WiFi connect failed for scheduled refresh");
      WiFi.disconnect(true);
      // Must restart advertising even on failure
      NimBLEDevice::startAdvertising();
    }
  }
}
