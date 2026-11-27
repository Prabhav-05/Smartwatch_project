#pragma once
#include <stdint.h>
#include "config.h"

// Voltage cannot prove external power. Only request a short USB enumeration
// opportunity for a sudden rise between adjacent readings at a stable OLED load.
// Never compare against the minute-scale battery EMA: dimming a loaded battery
// otherwise looks like a new charger repeatedly until that EMA catches up.
class UsbRecoveryDetector {
 public:
  static constexpr uint32_t SETTLE_MS = 10000;
  static constexpr uint32_t COOLDOWN_MS = 120000;
  bool observe(int mv, uint16_t load, uint32_t now) {
    if (mv < 2800 || mv > 4500) { seeded_ = false; return false; }
    if (!seeded_) {
      seeded_ = true; previousMv_ = mv; previousAt_ = loadSince_ = now; load_ = load;
      return false;
    }
    if (load != load_) { load_ = load; loadSince_ = now; }
    const bool adjacent = now - previousAt_ <= 5000;
    const bool settled = now - loadSince_ >= SETTLE_MS;
    const bool ready = !triggered_ || now - triggeredAt_ >= COOLDOWN_MS;
    const bool rise = adjacent && settled && ready && mv - previousMv_ >= BATTERY_PLUG_JUMP_MV;
    previousMv_ = mv; previousAt_ = now;
    if (rise) { triggered_ = true; triggeredAt_ = now; }
    return rise;
  }
 private:
  bool seeded_ = false, triggered_ = false;
  int previousMv_ = 0;
  uint16_t load_ = 0;
  uint32_t previousAt_ = 0, loadSince_ = 0, triggeredAt_ = 0;
};
