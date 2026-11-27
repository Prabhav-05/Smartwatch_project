#pragma once
#include <stdint.h>

namespace oled {
// Ten-minute transitions at 07:00, 11:00, 15:00 and 19:00; integer permille.
inline uint16_t dailyFactor(uint16_t minute) {
  minute %= 1440;
  if (minute < 420) return 800;
  if (minute < 430) return 800 + (minute - 420) * 20;
  if (minute < 660) return 1000;
  if (minute < 670) return 1000 + (minute - 660) * 15;
  if (minute < 900) return 1150;
  if (minute < 910) return 1150 - (minute - 900) * 15;
  if (minute < 1140) return 1000;
  if (minute < 1150) return 1000 - (minute - 1140) * 20;
  return 800;
}
inline uint8_t scheduledPercent(uint8_t base, bool automatic, bool timeValid, uint16_t minute) {
  uint32_t value = (uint32_t)(base > 100 ? 100 : base) *
      (automatic && timeValid ? dailyFactor(minute) : 1000);
  value = (value + 500) / 1000;
  return value > 100 ? 100 : value;
}
struct BrightnessSettings {
  uint8_t base = 70;
  bool automatic = true, pending = false;
  uint32_t revision = 0;
  bool adjust(int step) {
    int next = (int)base + step;
    if (next < 0) next = 0; if (next > 100) next = 100;
    if (next == base) return false;
    base = next; pending = true; if (!++revision) ++revision;
    return true;
  }
  bool accepts(uint32_t ack) const { return !pending || ack == revision; }
  bool remote(uint32_t ack, uint8_t value, bool enabled) {
    if (value > 100 || !accepts(ack)) return false;
    // A receipt for an offline edit must acknowledge that exact saved value.
    if (pending && (value != base || enabled != automatic)) return false;
    base = value; automatic = enabled; pending = false;
    return true;
  }
};
}
