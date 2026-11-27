#pragma once
#include <stdint.h>
#include <string.h>

namespace calendar {
static constexpr uint8_t CAPACITY = 32;
struct Event {
  uint32_t start = 0, end = 0;
  bool allDay = false;
  char title[48] = {}, place[32] = {};
  uint32_t identity = 0;
  int32_t startOffset = 0, endOffset = 0;
};
struct Window {
  Event events[CAPACITY];
  uint32_t date = 0, receivedAt = 0, version = 0;
  uint32_t utcStart = 0, utcEnd = 0;
  int32_t utcOffset = 0;
  uint16_t offset = 0, total = 0, allDayTotal = 0;
  uint8_t count = 0, status = 0; // 0 OK, 1 permission, 2 failed
  bool known = false;
};
class Store {
  struct Transfer {
    Window data;
    uint32_t id = 0, mask = 0, latest = 0;
    bool active = false;
  } staging[2];
 public:
  Window days[2];
  void resetTransfers() {
    for (auto &s : staging) { s.active = false; s.latest = 0; }
  }
  bool begin(uint32_t id, uint8_t day, uint32_t date, uint16_t offset, uint16_t total, uint8_t count, uint16_t allDayTotal = 0,
             uint32_t utcStart = 0, uint32_t utcEnd = 0, int32_t utcOffset = 0) {
    if (!id || day > 1 || count > CAPACITY || offset > total || (uint32_t)offset + count > total ||
        (total && !count) || allDayTotal > total || (date % 86400)) return false;
    const uint32_t begin = utcStart ? utcStart : date, end = utcEnd ? utcEnd : date + 86400;
    if (end <= begin || end - begin > 172800 || utcOffset < -86400 || utcOffset > 86400) return false;
    auto &s = staging[day];
    if (s.latest && (int32_t)(id - s.latest) <= 0) return false;
    s.id = s.latest = id; s.mask = 0; s.active = true;
    s.data.date = date; s.data.offset = offset; s.data.total = total; s.data.count = count;
    s.data.version = id; s.data.allDayTotal = allDayTotal;
    s.data.utcStart = begin;
    s.data.utcEnd = end;
    s.data.utcOffset = utcOffset;
    s.data.status = 0; s.data.known = true;
    return true;
  }
  bool item(uint32_t id, uint8_t index, const Event &event) {
    for (auto &s : staging) if (s.active && s.id == id) {
      if (index >= s.data.count || event.end <= event.start ||
          event.end <= s.data.utcStart || event.start >= s.data.utcEnd) return false;
      for (int i = 0; i < s.data.count; ++i)
        if (i != index && (s.mask & (1UL << i)) && s.data.events[i].identity == event.identity &&
            s.data.events[i].start == event.start) return false;
      s.data.events[index] = event; s.mask |= 1UL << index; return true;
    }
    return false;
  }
  bool commit(uint32_t id, uint32_t now) {
    for (int d = 0; d < 2; ++d) {
      auto &s = staging[d];
      if (!s.active || s.id != id) continue;
      uint32_t expected = s.data.count == 32 ? UINT32_MAX : ((1UL << s.data.count) - 1);
      if (s.mask != expected) return false;
      s.data.receivedAt = now; days[d] = s.data; s.active = false; return true;
    }
    return false;
  }
  void failure(uint8_t day, uint8_t status) {
    if (day < 2 && status <= 2) { staging[day].active = false; days[day].status = status; }
  }
};
}
