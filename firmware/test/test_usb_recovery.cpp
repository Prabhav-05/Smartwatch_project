#include "../smartwatch/usb_recovery_policy.h"
#include <assert.h>
#include <stdio.h>

int main() {
  UsbRecoveryDetector d;
  assert(!d.observe(3800, 100, 0));
  for (uint32_t t = 2000; t < 20000; t += 2000) assert(!d.observe(3800, 100, t));
  assert(!d.observe(3880, 0x103, 20000)); // OLED off: 80 mV load recovery
  for (uint32_t t = 22000; t < 60000; t += 2000) assert(!d.observe(3880, 0x103, t));
  assert(d.observe(3940, 0x103, 60000)); // plug-in at a stable load
  assert(!d.observe(4000, 0x103, 62000)); // no repeated discovery windows
  assert(!d.observe(4060, 0x103, 64000));
  assert(!d.observe(4200, 0x103, 200000)); // long gap is not plug evidence
  assert(!d.observe(5000, 0x103, 202000)); // invalid ADC
  assert(!d.observe(4200, 0x103, 204000));
  UsbRecoveryDetector w;
  assert(!w.observe(3800, 3, 0xffffd000UL));
  for (uint32_t n = 2000; n <= 14000; n += 2000)
    assert(!w.observe(3800, 3, uint32_t(0xffffd000UL + n)));
  assert(w.observe(3860, 3, uint32_t(0xffffd000UL + 16000)));
  assert(!w.observe(3920, 3, uint32_t(0xffffd000UL + 18000)));
  puts("USB discovery: load recovery, repeated rises, long gaps, invalid ADC and wrap passed.");
}
