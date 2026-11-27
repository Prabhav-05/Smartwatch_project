#include "../smartwatch/agenda_protocol.h"
#include "../smartwatch/brightness_policy.h"
#include "../smartwatch/brightness_hold.h"
#include <assert.h>
#include <stdio.h>

static calendar::Event event(uint32_t id, uint32_t start = 90000) {
  calendar::Event e; e.start = start; e.end = start + 100; e.identity = id;
  return e;
}
int main() {
  calendar::Store store;
  assert(!store.begin(1, 0, 86400, 0, 1, 1, 0, 100000, 90000));
  assert(!store.begin(1, 0, 86400, 0, 1, 1, 0, 100000, 300000));
  assert(!store.begin(1, 0, 86400, 0, 1, 1, 0, 86400, 172800, 90000));
  assert(store.begin(1, 0, 86400, 0, 1, 1));
  assert(!store.commit(1, 90000));
  assert(store.item(1, 0, event(1)) && store.item(1, 0, event(1)));
  assert(store.commit(1, 90000) && store.days[0].total == 1);
  assert(store.begin(2, 0, 86400, 0, 12, 12));
  assert(!store.commit(2, 90001) && store.days[0].total == 1);
  for (int i = 0; i < 12; ++i) assert(store.item(2, i, event(i + 1)));
  assert(store.commit(2, 90002) && store.days[0].total == 12);
  // Independent day transfers can interleave while the live list stays intact.
  assert(store.begin(3, 0, 86400, 0, 40, 32));
  assert(store.begin(4, 1, 172800, 0, 1, 1));
  for (int i = 0; i < 32; ++i) assert(store.item(3, i, event(i + 1)));
  assert(store.item(4, 0, event(99, 180000)));
  assert(store.commit(4, 90003) && store.days[0].total == 12);
  assert(store.commit(3, 90004) && store.days[0].count == 32 && store.days[0].total == 40);
  assert(!store.begin(2, 0, 86400, 0, 1, 1)); // stale snapshot cannot replace current
  assert(store.begin(5, 0, 86400, 32, 40, 8));
  for (int i = 0; i < 8; ++i) assert(store.item(5, i, event(33 + i)));
  assert(store.commit(5, 90005) && store.days[0].offset == 32);
  assert(!store.item(3, 0, event(1)));
  store.failure(0, 2); assert(store.days[0].total == 40 && store.days[0].status == 2);
  store.resetTransfers();
  assert(store.begin(1, 0, 86400, 0, 2, 2));
  assert(store.item(1, 0, event(1)));
  assert(!store.item(1, 1, event(1))); // repeated occurrence must not occupy two slots
  assert(!store.commit(1, 90006) && store.days[0].total == 40);
  assert(store.begin(2, 0, 86400, 0, 0, 0));
  assert(store.commit(2, 90007) && store.days[0].known && store.days[0].total == 0);
  assert(calendar::apply(store, "ABEGIN|3|0|86400|0|1|1|0|86400|172800|0", 90008) == 1);
  assert(calendar::apply(store, "AITEM|3|0|90000|90100|0|123|0|0|Event|Room", 90008) == 1);
  assert(calendar::apply(store, "AEND|3", 90008) == 1);
  assert(calendar::apply(store, "AITEM|3|0|90000|1|0|123|0|0|Bad|", 90008) == 0);
  assert(!calendar::shape("ABEGIN|4|0|86400|0|1|33|0|86400|172800|0"));
  assert(!calendar::shape("AITEM|3|0|90000|90100|0|123|99999|0|Bad|"));
  // A 25-hour day keeps UTC ordering; per-event offsets preserve repeated-hour labels.
  store.resetTransfers();
  assert(store.begin(1, 0, 86400, 0, 1, 1, 0, 100000, 190000, -18000));
  auto dst = event(7, 110000); dst.end = 111800; dst.startOffset = -14400; dst.endOffset = -18000;
  assert(store.item(1, 0, dst) && store.commit(1, 120000));

  using namespace oled;
  assert(scheduledPercent(60, true, true, 720) == 69);
  assert(scheduledPercent(60, true, true, 1200) == 48);
  assert(scheduledPercent(60, true, true, 419) == 48);
  assert(scheduledPercent(60, true, true, 430) == 60);
  assert(scheduledPercent(60, true, true, 659) == 60);
  assert(scheduledPercent(60, true, true, 660) == 60);
  assert(scheduledPercent(60, true, true, 670) == 69);
  assert(scheduledPercent(60, true, true, 910) == 60);
  assert(scheduledPercent(60, true, true, 1140) == 60);
  assert(scheduledPercent(60, true, true, 1150) == 48);
  assert(scheduledPercent(60, false, true, 720) == 60);
  assert(scheduledPercent(60, true, false, 720) == 60);
  assert(scheduledPercent(100, true, true, 720) == 100);
  BrightnessSettings s; s.base = 60;
  assert(s.adjust(5) && s.base == 65 && s.pending && s.revision == 1);
  assert(!s.remote(0, 60, true) && s.base == 65); // reconnect's older setting cannot clobber offline edit
  assert(!s.remote(1, 60, true)); // matching revision with a different value isn't a receipt
  assert(s.remote(1, 65, true) && !s.pending);
  assert(s.remote(0, 40, false) && s.base == 40 && !s.automatic);
  s.base = 100; assert(!s.adjust(5)); s.base = 0; assert(!s.adjust(-5));
  s.revision = UINT32_MAX; assert(s.adjust(5) && s.revision == 1);
  BrightnessHold hold;
  hold.begin(5, 5, 1000);
  assert(hold.active() && hold.nextMs(1100) == 150);
  assert(hold.tick(true, 5, 1249) == 0);
  assert(hold.tick(true, 5, 1250) == 5);
  assert(hold.tick(true, 5, 5000) == 5); // no catch-up burst after a delayed frame
  assert(hold.tick(true, 5, 5000) == 0);
  assert(hold.tick(true, 0, 5250) == 0 && !hold.active());
  hold.begin(-5, 10, 6000);
  assert(hold.tick(true, 10, 6250) == -5);
  assert(hold.tick(true, 14, 6500) == 0 && !hold.active()); // new press, same button
  assert(hold.tick(true, 14, 7000) == 0); // must receive a fresh long press
  hold.begin(-5, 14, 7000);
  assert(hold.tick(false, 14, 7250) == 0 && !hold.active()); // page/overlay/sleep
  hold.begin(5, 3, 8000); assert(!hold.active()); // both buttons
  hold.begin(5, 0, 8000); assert(!hold.active()); // release or serial shortcut
  hold.begin(5, 10, 8000); assert(!hold.active()); // opposite direction
  hold.begin(5, 17, UINT32_MAX - 100);
  assert(hold.tick(true, 17, 149) == 5); // millis rollover
  hold.stop(); assert(hold.tick(true, 17, 399) == 0);
  puts("Atomic agenda windows and scheduled/offline brightness tests passed.");
}
