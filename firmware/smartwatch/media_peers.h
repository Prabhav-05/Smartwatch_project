#pragma once
#include <stdint.h>
#include <string>
#include "transport_protocol.h"

// Pure routing state. Only loop() touches this; BLE callbacks enqueue events.
enum PeerKind : uint8_t { PEER_UNKNOWN, PEER_PHONE, PEER_MAC };
struct MediaPeer {
  uint16_t handle = 0xffff;
  PeerKind kind = PEER_UNKNOWN;
  bool active = false, hid = false, tx = false, known = false, playing = false;
  uint16_t interval = 0, latency = 0;
  uint64_t revision = 0;
  bool encrypted = false, bonded = false, preBonded = false, identified = false;
  uint32_t connectedMs = 0, trafficMs = 0, lastParamRequestMs = 0;
  uint32_t epoch = 0;
  bool paramRequested = false;
  std::string identity;
  transport::Receipts receipts;
  std::string artist, title;
  bool authorized() const { return active && encrypted && bonded && kind != PEER_UNKNOWN; }
};
struct MediaPeers {
  static constexpr int CAPACITY = 3;
  MediaPeer peers[CAPACITY];
  uint64_t revision = 0;

  MediaPeer *find(uint16_t handle) {
    for (auto &p : peers) if (p.active && p.handle == handle) return &p;
    return nullptr;
  }
  void connect(uint16_t handle) {
    if (find(handle)) return;
    for (auto &p : peers) if (!p.active) {
      p = MediaPeer{}; p.handle = handle; p.active = true; return;
    }
  }
  void disconnect(uint16_t handle) {
    if (auto *p = find(handle)) *p = MediaPeer{};
  }
  const MediaPeer *phone() const {
    for (const auto &p : peers) if (p.authorized() && p.kind == PEER_PHONE) return &p;
    return nullptr;
  }
  bool hasMac() const {
    for (const auto &p : peers)
      if (p.authorized() && p.kind == PEER_MAC) return true;
    return false;
  }
  void setMedia(uint16_t handle, const std::string &artist, const std::string &title, bool playing) {
    if (auto *p = find(handle)) {
      p->known = true; p->artist = artist; p->title = title;
      p->playing = playing; p->revision = ++revision;
    }
  }
  const MediaPeer *source() const {
    const MediaPeer *best = nullptr;
    for (const auto &p : peers) {
      if (!p.authorized() || !p.known || p.title.empty()) continue;
      if (!best || (p.playing && !best->playing) ||
          (p.playing == best->playing && p.revision > best->revision)) best = &p;
    }
    return best;
  }
  const MediaPeer *commandTarget() const {
    if (const auto *p = source()) return p;
    // With no metadata, prefer the Mac remote, including a host using HID alone.
    for (const auto &p : peers)
      if (p.authorized() && p.kind == PEER_MAC && p.tx) return &p;
    for (const auto &p : peers)
      if (p.authorized() && p.hid && p.kind == PEER_MAC) return &p;
    return phone();
  }
};
