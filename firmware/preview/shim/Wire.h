#pragma once
#include <cstdint>
#include <cstddef>
// Host stand-in for Wire that feeds an SSD1327 RAM simulator.
class TwoWire {
 public:
  void begin() {}
  void setClock(uint32_t) {}
  void beginTransmission(uint8_t addr);
  size_t write(uint8_t b);
  size_t write(const uint8_t *d, size_t n);
  uint8_t endTransmission(bool stop = true);
  uint8_t requestFrom(uint8_t, uint8_t) { return 0; }
  int read() { return 0; }
};
extern TwoWire Wire;
extern uint8_t g_oledRam[128][64];  // [row][byte column]
