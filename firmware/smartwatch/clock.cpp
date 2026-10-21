#include "clock.h"
#include "config.h"
#include "motion.h"
#include "protocol_parse.h"

#include <Arduino.h>
#include <Wire.h>
#include <sys/time.h>
#include <time.h>

// =============================================================================
// clock.cpp — system-clock time, set by the phone, optional DS3231 backup
// =============================================================================

static RTC_DS3231 rtc;
static bool hasRtc = false;

static const time_t VALID_AFTER = 1704067200;  // 2024-01-01: anything earlier = never set

static void setSystemTime(time_t localEpoch) {
  struct timeval tv = {localEpoch, 0};
  settimeofday(&tv, nullptr);
}

// When a DS3231 loses power its EOSC bit can stop the oscillator even after
// new time is written. Clear just that bit and leave the rest alone.
static void rtcEnsureOscillatorRunning() {
  Wire.beginTransmission(RTC_ADDR);
  Wire.write((uint8_t)0x0E);
  if (Wire.endTransmission(false) != 0) return;
  if (Wire.requestFrom((uint8_t)RTC_ADDR, (uint8_t)1) != 1) return;
  uint8_t ctrl = Wire.read();
  if (!(ctrl & 0x80)) return;
  Wire.beginTransmission(RTC_ADDR);
  Wire.write((uint8_t)0x0E);
  Wire.write((uint8_t)(ctrl & 0x7F));
  Wire.endTransmission();
}

void clockSetup() {
  if (!USE_DS3231) {
    Serial.println("[Clock] No DS3231 configured — time comes from the phone");
    return;
  }
  // An MPU6050 with AD0 unconnected sits at 0x68 too, and RTClib's begin()
  // only checks for an ACK: don't write the time into the motion sensor.
  Wire.beginTransmission(RTC_ADDR);
  hasRtc = (Wire.endTransmission() == 0) && !motionIsMpuAt(RTC_ADDR) && rtc.begin();
  if (!hasRtc) {
    Serial.println("[Clock] No DS3231 — time comes from the phone");
    return;
  }
  rtc.disable32K();                  // unused outputs
  rtc.writeSqwPinMode(DS3231_OFF);
  if (rtc.lostPower()) {
    Serial.println("[Clock] DS3231 found but lost power — waiting for the phone");
    return;
  }
  setSystemTime((time_t)rtc.now().unixtime());
  Serial.println("[Clock] Time restored from DS3231");
}

DateTime clockNow() {
  return DateTime((uint32_t)time(nullptr));
}

uint32_t clockEpochNow() {
  return (uint32_t)time(nullptr);
}

bool clockValid() {
  return time(nullptr) > VALID_AFTER;
}

uint32_t clockMsToNextSecond() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return 1000 - (uint32_t)(tv.tv_usec / 1000) + 5;
}

uint32_t clockMsToNextMinute() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  uint32_t into = (uint32_t)(tv.tv_sec % 60) * 1000 + (uint32_t)(tv.tv_usec / 1000);
  return 60000 - into + 5;
}

bool clockInDndWindow() {
  if (!dndEnabled || dndStartMin < 0 || dndEndMin < 0 || !clockValid()) return false;
  DateTime t = clockNow();
  return minuteInWindow(t.hour() * 60 + t.minute(), dndStartMin, dndEndMin);
}

bool clockHasRtc() { return hasRtc; }

bool clockSetLocal(long long localEpoch) {
  long long drift = (long long)time(nullptr) - localEpoch;
  bool moved = !clockValid() || drift > 1 || drift < -1;
  if (moved) {
    setSystemTime((time_t)localEpoch);
    Serial.printf("[Clock] Set from phone (drift %llds)\n", drift);
  }
  if (hasRtc && (moved || rtc.lostPower())) {
    rtcEnsureOscillatorRunning();
    rtc.adjust(DateTime((uint32_t)localEpoch));  // also clears the OSF flag
  }
  return moved;
}
