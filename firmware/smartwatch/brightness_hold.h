#pragma once
#include <stdint.h>

namespace oled {
// Armed only by an accepted long press on Brightness. Raw release/chord state
// stops it before another step; delayed frames never catch up with a burst.
class BrightnessHold {
 public:
  static constexpr uint32_t INTERVAL_MS = 250;
  void begin(int step, uint32_t held, uint32_t now) {
    token = (held & 3) == (step > 0 ? 1u : 2u) ? held : 0;
    last = now;
  }
  int tick(bool allowed, uint32_t held, uint32_t now) {
    if (!allowed || held != token) stop();
    if (!token || now - last < INTERVAL_MS) return 0;
    last = now;
    return (token & 3) == 1 ? 5 : -5;
  }
  bool active() const { return token != 0; }
  void stop() { token = 0; }
  uint32_t nextMs(uint32_t now) const {
    const uint32_t elapsed = now - last;
    return elapsed < INTERVAL_MS ? INTERVAL_MS - elapsed : 0;
  }
 private:
  uint32_t token = 0;
  uint32_t last = 0;
};
}
