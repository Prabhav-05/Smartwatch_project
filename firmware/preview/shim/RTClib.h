#pragma once
// Host stand-in for RTClib: DateTime math plus a settable fake DS3231.
#include <cstdint>
#include <ctime>

#ifdef _WIN32
inline time_t portable_timegm(struct tm *t) { return _mkgmtime(t); }
inline void portable_gmtime(const time_t *t, struct tm *out) { gmtime_s(out, t); }
#else
inline time_t portable_timegm(struct tm *t) { return timegm(t); }
inline void portable_gmtime(const time_t *t, struct tm *out) { gmtime_r(t, out); }
#endif

class DateTime {
 public:
  DateTime(uint32_t t = 946684800) : t_(t) { calc(); }
  DateTime(uint16_t y, uint8_t mo, uint8_t d, uint8_t h = 0, uint8_t mi = 0, uint8_t s = 0) {
    struct tm tmv = {}; tmv.tm_year = y - 1900; tmv.tm_mon = mo - 1; tmv.tm_mday = d;
    tmv.tm_hour = h; tmv.tm_min = mi; tmv.tm_sec = s; t_ = (uint32_t)portable_timegm(&tmv); calc();
  }
  DateTime(const char *, const char *) : DateTime(2026, 1, 1) {}
  uint16_t year() const { return tm_.tm_year + 1900; }
  uint8_t month() const { return tm_.tm_mon + 1; }
  uint8_t day() const { return tm_.tm_mday; }
  uint8_t hour() const { return tm_.tm_hour; }
  uint8_t minute() const { return tm_.tm_min; }
  uint8_t second() const { return tm_.tm_sec; }
  uint8_t dayOfTheWeek() const { return tm_.tm_wday; }
  uint32_t unixtime() const { return t_; }
 private:
  void calc() { time_t tt = t_; portable_gmtime(&tt, &tm_); }
  uint32_t t_; struct tm tm_ = {};
};
class RTC_DS3231 {
 public:
  bool begin() { return true; }
  DateTime now() { return DateTime(fakeNow); }
  void adjust(const DateTime &d) { fakeNow = d.unixtime(); }
  bool lostPower() { return false; }
  uint32_t fakeNow = 0;
};
