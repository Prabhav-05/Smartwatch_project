#pragma once
#include <stdint.h>
#include <stddef.h>
uint32_t millis();
void esp_restart();
struct TestSerial {
  template <typename... T> void printf(const char *, T...) {}
  void println(const char *) {}
};
extern TestSerial Serial;
