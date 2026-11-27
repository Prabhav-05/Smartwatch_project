#pragma once
#include <stdint.h>

// SSD1327 contrast controls OLED segment current, not a backlight. These are
// register values, not calibrated nits. No ambient-light sensor is fitted.
namespace oled {
inline uint8_t activeContrast(uint8_t percent, bool quiet, bool saver) {
  const uint32_t p = percent > 100 ? 100 : percent;
  // Keep 0% readable at the lowest nonzero segment-current setting.
  // Register 0 is legal but can extinguish the pixels.
  uint32_t current = 1 + (254 * p * p + 5000) / 10000;
  if (quiet && current > 48) current = 48;
  if (saver && current > 64) current = 64;
  return static_cast<uint8_t>(current);
}
inline uint8_t dimContrast(uint8_t active) {
  uint8_t dim = active / 5;
  if (dim < 3) dim = 3;
  return dim > active ? active : dim;
}
inline uint8_t aodContrast(uint8_t active) {
  uint8_t dim = dimContrast(active);
  return dim < 3 ? dim : 3;
}
inline uint8_t alertContrast(uint8_t active, bool quiet) {
  const uint16_t cap = quiet ? 64 : 255;
  uint16_t value = active + active / 3;
  return static_cast<uint8_t>(value > cap ? cap : value);
}

class ContrastRamp {
 public:
  void reset(uint8_t value, uint32_t now) { from_ = target_ = value_ = value; start_ = now; duration_ = 0; }
  void target(uint8_t value, uint32_t now, uint16_t duration) {
    if (value == target_) return;
    sample(now); from_ = value_; target_ = value; start_ = now; duration_ = duration;
    if (!duration) value_ = value;
  }
  uint8_t sample(uint32_t now) {
    uint32_t elapsed = now - start_;
    if (!duration_ || elapsed >= duration_) value_ = target_;
    else value_ = static_cast<uint8_t>(static_cast<int32_t>(from_) +
             (static_cast<int32_t>(target_) - from_) * static_cast<int32_t>(elapsed) / duration_);
    return value_;
  }
  bool moving(uint32_t now) const { return duration_ && now - start_ < duration_; }
  uint8_t value() const { return value_; }
 private:
  uint8_t from_ = 8, target_ = 8, value_ = 8;
  uint32_t start_ = 0;
  uint16_t duration_ = 0;
};
}
