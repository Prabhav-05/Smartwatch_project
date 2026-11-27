#include "../smartwatch/motion_algo.h"
#include <assert.h>
#include <stdio.h>

int main() {
  StillnessTracker s;
  s.feed(0, 0, 1000, 0);
  for (uint32_t t = 40; t <= 600000; t += 40) {
    // Normal sensor noise must not keep the AOD on indefinitely.
    s.feed(t % 80 ? 12 : -12, 8, 1003, t);
  }
  assert(s.idleMs(600000) == 600000);
  s.feed(900, 0, 1000, 600040); // a single spike is ignored
  s.feed(0, 0, 1000, 600080);
  assert(s.idleMs(600080) == 600080);
  s.feed(150, 0, 985, 600120);
  s.feed(150, 0, 985, 600160); // actual tilt, even though |gravity| barely changed
  assert(s.idleMs(600160) == 0);
  assert(s.idleMs(1200160) == 600000);
  StillnessTracker wrap;
  wrap.feed(0, 0, 1000, 0xfffffff0UL);
  assert(wrap.idleMs(0x10) == 32);
  puts("All physical inactivity tests passed.");
}
