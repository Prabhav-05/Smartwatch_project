#pragma once
// Host stand-in for the bits of Arduino.h the watch UI code uses.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#define IRAM_ATTR
#define RTC_DATA_ATTR
#define F(x) x
#define HIGH 1
#define LOW 0
extern uint32_t g_fakeMillis;
inline uint32_t millis() { return g_fakeMillis; }
inline void delay(uint32_t) {}
struct FakeSerial {
  template <typename... A> int printf(const char *fmt, A... a) { return 0; }
  void println(const char * = "") {}
  void print(const char *) {}
  int available() { return 0; }
  int read() { return -1; }
  void begin(unsigned long) {}
};
extern FakeSerial Serial;
