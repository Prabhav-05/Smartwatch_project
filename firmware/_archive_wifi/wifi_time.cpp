#include "wifi_time.h"
#include "config.h"
#include <WiFi.h>
#include <RTClib.h>
#include <time.h>
#include <Arduino.h>
#include <NimBLEDevice.h>

// =============================================================================
// wifi_time.cpp — WiFi NTP sync + DS3231 correction
// =============================================================================
// BLOCKING NOTE: wifiConnect() polls with delay(200) for up to 15 s, and
// doSync() waits a further 10 s for SNTP. Total worst-case: ~25 s of loop()
// being blocked. This only occurs at boot and every NTP_SYNC_INTERVAL_MS
// (~6 h). Button presses and BLE writes are missed during that window.
// Accepted tradeoff for simplicity; async WiFi would require a state machine.

extern RTC_DS3231 rtc;   // defined in smartwatch.ino

static uint32_t lastSyncMs = 0;
static bool     busy       = false;

// WiFi connection helper — returns true on success
static bool wifiConnect() {
    if (WiFi.status() == WL_CONNECTED) return true;

    Serial.print("[WiFi] Connecting to ");
    Serial.print(WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED) {
        if (millis() - start > 15000) {   // 15s timeout
            Serial.println("\n[WiFi] Connection timed out");
            WiFi.disconnect(true);
            return false;
        }
        delay(200);   // acceptable here — only during boot or scheduled sync
        Serial.print(".");
    }
    Serial.print("\n[WiFi] Connected, IP: ");
    Serial.println(WiFi.localIP());
    return true;
}

static void wifiDisconnect() {
    WiFi.disconnect(true);
    Serial.println("[WiFi] Disconnected (STA-idle, BLE radio alive)");
}

// Perform the actual sync — blocks briefly but only on schedule
static void doSync() {
    busy = true;
    Serial.println("[NTP] Starting time sync...");

    if (!wifiConnect()) {
        // Stamp the schedule even on failure. Otherwise lastSyncMs stays 0 and
        // tickWifiTime() believes it is still in "first run" forever, so the
        // clock would never retry until reboot.
        lastSyncMs = millis();
        busy = false;
        return;
    }

    // Configure NTP with primary + fallback server
    configTime(NTP_GMT_OFFSET_S, NTP_DST_OFFSET_S, NTP_SERVER, NTP_SERVER2);

    // Wait for SNTP to set the system clock (up to NTP_WAIT_MS)
    struct tm timeinfo;
    uint32_t start = millis();
    bool got = false;
    while (millis() - start < (uint32_t)NTP_WAIT_MS) {
        if (getLocalTime(&timeinfo)) {
            got = true;
            break;
        }
        // Fallback: check raw time() — sometimes SNTP sets epoch before
        // getLocalTime() succeeds on cold boot
        time_t rawNow = time(nullptr);
        if (rawNow > 1700000000UL) {   // sanity: after Nov 2023
            localtime_r(&rawNow, &timeinfo);
            got = true;
            break;
        }
        delay(500);
    }

    if (got) {
        // Write NTP time into DS3231 using LOCAL time fields directly.
        // DO NOT use mktime() here — mktime() strips the timezone offset and
        // returns a UTC Unix epoch. DateTime((uint32_t)t) would then write UTC
        // to the RTC registers, causing rtc.now() to show IST−5:30 (UTC).
        // getLocalTime() already gives us IST, so write the fields as-is.

        // 1. Explicitly clear the DS3231 EOSC (oscillator-stop) flag.
        //    When the RTC loses power its internal OSF bit gets set and
        //    EOSC is cleared, which can freeze the oscillator even after
        //    rtc.adjust() writes new register values.
        Wire.setClock(100000);
        Wire.beginTransmission(0x68); // DS3231 I2C address
        Wire.write(0x0E);             // Control register
        Wire.write(0x00);             // Clear EOSC (bit7=0 = oscillator ON) + clear all flags
        Wire.endTransmission();

        Wire.beginTransmission(0x68);
        Wire.write(0x0F);             // Status register
        Wire.write(0x00);             // Clear OSF (oscillator-stop flag) + all alarm flags
        Wire.endTransmission();

        // 2. Now write the actual time
        rtc.adjust(DateTime(
            (uint16_t)(timeinfo.tm_year + 1900),
            (uint8_t)(timeinfo.tm_mon + 1),
            (uint8_t)timeinfo.tm_mday,
            (uint8_t)timeinfo.tm_hour,
            (uint8_t)timeinfo.tm_min,
            (uint8_t)timeinfo.tm_sec
        ));
        Wire.setClock(400000);

        Serial.printf("[NTP] DS3231 write attempted: %04d-%02d-%02d %02d:%02d:%02d (IST)\n",
                      timeinfo.tm_year + 1900, timeinfo.tm_mon + 1, timeinfo.tm_mday,
                      timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);

        // 3. Readback from DS3231 to verify the write actually stuck
        delay(10);
        DateTime verify = rtc.now();
        Serial.printf("[NTP] DS3231 readback: %04d-%02d-%02d %02d:%02d:%02d\n",
                      verify.year(), verify.month(), verify.day(),
                      verify.hour(), verify.minute(), verify.second());
        if (verify.year() < 2020) {
            Serial.println("[NTP] ERROR: DS3231 write FAILED — readback shows old/epoch time!");
        } else {
            Serial.println("[NTP] DS3231 verified OK");
        }
    } else {
        Serial.println("[NTP] Failed to get time from server");
    }

    // Do NOT disconnect here — weather.cpp will call fetch next, reusing WiFi.
    // Weather tick calls wifiDisconnect() after its own fetch completes.
    busy = false;
    lastSyncMs = millis();
}

// ---- Public API -------------------------------------------------------------

void wifiTimeSetup() {
    WiFi.mode(WIFI_STA);
    // Stop BLE advertising while WiFi is active to prevent coexistence crash.
    // Any existing BLE connection is preserved — only new connections are blocked.
    NimBLEDevice::stopAdvertising();
    doSync();
    // NOTE: Do NOT rely on fetchWeather() to restart advertising.
    // If NTP fails (WiFi timeout), fetchWeather() sees no connection and
    // returns immediately, leaving advertising permanently off.
    // Always restart here; fetchWeather() will stop/restart again if it runs.
    NimBLEDevice::startAdvertising();
}

void tickWifiTime() {
    // Prevent re-entry while another WiFi op is running
    if (busy) return;

    bool firstRun = (lastSyncMs == 0);
    if (firstRun) return;  // handled by wifiTimeSetup()

    if ((millis() - lastSyncMs) >= NTP_SYNC_INTERVAL_MS) {
        doSync();
    }
}

void syncNow() {
    doSync();
}

bool wifiIsBusy() {
    return busy;
}
