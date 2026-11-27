#pragma once
#include <stdint.h>
#include <string>

namespace transport {
inline bool canEnrollOwner(bool encrypted, bool bonded, bool matchesOwner,
                           bool emptyRole, bool existingBond, bool physicalWindow) {
  return encrypted && bonded && (matchesOwner || physicalWindow || (emptyRole && existingBond));
}
// Parse strictly: malformed IDs never become an accidentally executable command.
inline bool sequence(const std::string &wire, uint32_t &id, std::string &payload) {
  if (wire.compare(0, 4, "SEQ|") != 0) return false;
  const size_t end = wire.find('|', 4);
  if (end == std::string::npos || end == 4 || end + 1 == wire.size()) return false;
  uint64_t value = 0;
  for (size_t i = 4; i < end; ++i) {
    if (wire[i] < '0' || wire[i] > '9') return false;
    value = value * 10 + (wire[i] - '0');
    if (value > UINT32_MAX) return false;
  }
  id = (uint32_t)value;
  payload = wire.substr(end + 1);
  return payload.compare(0, 4, "SEQ|") != 0;
}
struct Receipts {
  struct Item { uint32_t id = 0; bool used = false; std::string payload; } items[8];
  uint8_t next = 0;
  // 0 new, 1 already applied, -1 ID reused for another payload.
  int lookup(uint32_t id, const std::string &payload) const {
    for (const auto &item : items) if (item.used && item.id == id) return item.payload == payload ? 1 : -1;
    return 0;
  }
  void remember(uint32_t id, const std::string &payload) {
    items[next].id = id; items[next].payload = payload; items[next].used = true;
    next = (next + 1) % 8;
  }
};

// NimBLE may reuse a connection handle before loop() consumes queued writes.
// An epoch prevents a previous connection's state from reaching its successor.
struct ConnectionEpochs {
  struct Item { uint16_t handle = 0xffff; uint32_t epoch = 0; } items[3];
  uint32_t next = 0;
  uint32_t current(uint16_t handle) const {
    for (const auto &item : items) if (item.handle == handle) return item.epoch;
    return 0;
  }
  uint32_t begin(uint16_t handle) {
    clear(handle);
    for (auto &item : items) if (item.handle == 0xffff) {
      item.handle = handle;
      if (!++next) ++next;
      return item.epoch = next;
    }
    return 0;
  }
  void clear(uint16_t handle) {
    for (auto &item : items) if (item.handle == handle) item = Item{};
  }
};

// Connection handle belongs to one live BLE generation; it is revoked on disconnect.
struct OtaOwner {
  uint16_t handle = 0xffff;
  bool active = false;
  bool begin(uint16_t peer) {
    if (active) return false;
    active = true; handle = peer; return true;
  }
  bool owns(uint16_t peer) const { return active && handle == peer; }
  void clear() { active = false; handle = 0xffff; }
};
}
