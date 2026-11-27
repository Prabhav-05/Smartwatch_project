#include "../smartwatch/oled_policy.h"
#include "../smartwatch/charge_policy.h"
#include <assert.h>
#include <stdio.h>

int main() {
  uint8_t previous = 0;
  for (int p = 0; p <= 100; ++p) {
    uint8_t active = oled::activeContrast(p, false, false);
    assert(active >= previous && active >= 1); previous = active;
    assert(oled::dimContrast(active) <= active);
    assert(oled::aodContrast(active) <= oled::dimContrast(active));
    assert(oled::activeContrast(p, true, false) <= 48);
    assert(oled::activeContrast(p, false, true) <= 64);
    assert(oled::alertContrast(oled::activeContrast(p, true, false), true) <= 64);
  }
  assert(oled::activeContrast(0, false, false) == 1);
  assert(oled::dimContrast(1) == 1);
  assert(oled::aodContrast(1) == 1);
  assert(oled::activeContrast(100, false, false) == 255);
  assert(oled::activeContrast(50, false, false) < 100);
  oled::ContrastRamp ramp;
  ramp.reset(8, 0xfffffff0UL); ramp.target(128, 0xfffffff0UL, 200);
  assert(ramp.sample(0x54) == 68); // 100 ms, including millis wrap
  assert(ramp.sample(0xb8) == 128 && !ramp.moving(0xb8));
  ramp.target(3, 500, 200); assert(ramp.sample(600) <= 128 && ramp.sample(700) == 3);
  ChargeEstimate charge;
  assert(!charge.observe(3900, false, 0));
  assert(charge.observe(3920, false, 60000));
  assert(charge.observe(3920, false, 180000));
  assert(!charge.observe(3920, false, 240000)); // flat plateau expires
  assert(charge.observe(4100, true, 250000));
  assert(!charge.observe(4100, false, 250001)); // unplugged flat at full does not latch
  charge.noteRise(0xfffffff0UL);
  assert(charge.charging(false, 0x10));
  assert(!charge.charging(false, 180000));
  puts("OLED brightness/ramp and charging inference tests passed.");
}
