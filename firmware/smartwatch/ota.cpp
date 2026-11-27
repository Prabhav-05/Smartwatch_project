#include "ota.h"
#include "config.h"
#include "power.h"
#include "timers.h"
#include "transport_protocol.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <atomic>

#include <Arduino.h>
#include "esp_ota_ops.h"

// =============================================================================
// ota.cpp — see ota.h
// =============================================================================
// Flash writes happen right in the BLE callback: each chunk is ~240 bytes (a
// fraction of a millisecond to program), and with OTA_WITH_SEQUENTIAL_WRITES
// each 4 KB sector is erased only when the data reaches it, so no callback
// blocks for long. The phone waits for every write's response, which keeps
// the chunks in order without any buffering here.

#define OTA_STALL_MS   30000  // no chunk for this long: give up
#define OTA_REBOOT_MS  1500   // after END, time for the reply to reach the phone

enum : uint8_t { OP_START = 1, OP_DATA = 2, OP_END = 3, OP_ABORT = 4 };

static std::atomic<bool> active{false};
static std::atomic<bool> done{false};      // verified: reboot soon
static std::atomic<uint32_t> received{0};
static std::atomic<uint32_t> total{0};
static uint32_t lastChunkMs = 0;
static uint32_t          doneMs = 0;
static esp_ota_handle_t  handle = 0;
static const esp_partition_t *target = nullptr;
static transport::OtaOwner owner;
static std::atomic<uint16_t> ownerHandle{0xffff};
static std::atomic<uint32_t> currentSession{0}, revokedSession{0};
static uint32_t nextSession = 0;
static SemaphoreHandle_t updateMutex = nullptr;
static std::atomic<bool> bootHealthy{false};
static uint32_t healthySince = 0;
static uint32_t healthStartedMs = 0;
static bool healthStarted = false, healthyTiming = false;

// Arduino otherwise validates the image before sketch setup has even run.
extern "C" bool verifyRollbackLater() { return true; }

void otaSetup() { if (!updateMutex) updateMutex = xSemaphoreCreateMutex(); }
struct UpdateGuard {
  bool locked;
  UpdateGuard() : locked(updateMutex && xSemaphoreTake(updateMutex, pdMS_TO_TICKS(1000)) == pdTRUE) {}
  ~UpdateGuard() { if (locked) xSemaphoreGive(updateMutex); }
};

void otaConfirmBootHealth(bool healthy) {
  if (bootHealthy.load()) return;
  const uint32_t now = millis();
  if (!healthStarted) { healthStarted = true; healthStartedMs = now; }
  const esp_partition_t *running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  if (!running) return;
  const esp_err_t stateResult = esp_ota_get_state_partition(running, &state);
  const bool factory = running->subtype == ESP_PARTITION_SUBTYPE_APP_FACTORY;
  if (stateResult != ESP_OK && !factory) return;
  const bool pending = stateResult == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
  if (pending && now - healthStartedMs >= 60000) {
    Serial.println("[OTA] Boot health deadline expired - rolling back");
    esp_ota_mark_app_invalid_rollback_and_reboot();
    return;
  }
  if (!healthy) { healthyTiming = false; return; }
  if (!healthyTiming) { healthyTiming = true; healthySince = now; }
  if (now - healthySince < 10000) return;
  if (pending) {
    if (esp_ota_mark_app_valid_cancel_rollback() != ESP_OK) return;
  }
  bootHealthy = true;
  Serial.println("[OTA] Running firmware passed deferred boot health check");
}
bool otaBootHealthy() { return bootHealthy.load(); }

static uint32_t rd32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static size_t makeReply(uint8_t reply[6], uint8_t op, OtaStatus st) {
  reply[0] = op;
  reply[1] = st;
  const uint32_t r = received;
  for (int i = 0; i < 4; i++) reply[2 + i] = (uint8_t)(r >> (8 * i));
  return 6;
}

static void stop(bool abortWrite) {
  if (active && abortWrite) esp_ota_abort(handle);
  active = false;
  owner.clear();
  ownerHandle = 0xffff;
  currentSession = 0;
}

static void stopRevokedSession() {
  if (active && currentSession.load() == revokedSession.load()) stop(true);
}

size_t otaHandleWrite(uint16_t peer, const uint8_t *data, size_t len, uint8_t reply[6]) {
  if (!len) return 0;
  const uint8_t op = data[0];
  UpdateGuard guard;
  if (!guard.locked) return makeReply(reply, op, OTA_ERR_BUSY);
  stopRevokedSession();
  if (done) return makeReply(reply, op, OTA_ERR_BUSY);
  if (active && !owner.owns(peer)) return makeReply(reply, op, OTA_ERR_OWNER);
  if (op != OP_START && !owner.owns(peer)) return makeReply(reply, op, OTA_ERR_STATE);

  if (op == OP_START && len == 5) {
    if (active) return makeReply(reply, op, OTA_ERR_BUSY);
    done = false;
    received = 0;
    total = rd32(data + 1);
    target = esp_ota_get_next_update_partition(nullptr);
    if (!target || total == 0 || total > target->size) {
      Serial.printf("[OTA] %lu bytes don't fit the app slot\n", (unsigned long)total);
      return makeReply(reply, op, OTA_ERR_SIZE);
    }
    if (esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &handle) != ESP_OK) {
      Serial.println("[OTA] esp_ota_begin failed");
      return makeReply(reply, op, OTA_ERR_BEGIN);
    }
    owner.begin(peer);
    if (!++nextSession) ++nextSession;
    ownerHandle = peer; currentSession = nextSession;
    active = true;
    lastChunkMs = millis();
    // loop owns the power lock; callbacks only wake it.
    powerNotify();                  // loop: show the progress screen
    Serial.printf("[OTA] Receiving %lu bytes into %s\n", (unsigned long)total, target->label);
    return makeReply(reply, op, OTA_OK);
  }

  if (op == OP_DATA && len > 5) {
    if (!active) return makeReply(reply, op, OTA_ERR_STATE);
    const uint32_t off = rd32(data + 1);
    const size_t n = len - 5;
    if (off != received || n > total - received) {
      Serial.printf("[OTA] Chunk at %lu, expected %lu\n", (unsigned long)off, (unsigned long)received);
      stop(true);
      return makeReply(reply, op, OTA_ERR_OFFSET);
    }
    if (esp_ota_write(handle, data + 5, n) != ESP_OK) {  // also rejects a non-ESP32 image
      Serial.println("[OTA] Write failed");
      stop(true);
      return makeReply(reply, op, OTA_ERR_WRITE);
    }
    received = off + n;
    lastChunkMs = millis();
    return 0;  // the write response is the ack
  }

  if (op == OP_END && len == 1) {
    if (!active || received != total) {
      stop(true);
      return makeReply(reply, op, OTA_ERR_STATE);
    }
    const esp_err_t end = esp_ota_end(handle);  // checks the whole image
    active = false;
    owner.clear();
    ownerHandle = 0xffff; currentSession = 0;
    if (end != ESP_OK || esp_ota_set_boot_partition(target) != ESP_OK) {
      Serial.printf("[OTA] Image check failed (%s)\n", esp_err_to_name(end));
      return makeReply(reply, op, OTA_ERR_VERIFY);
    }
    Serial.println("[OTA] Done - restarting into the new firmware");
    done = true;
    doneMs = millis();
    powerNotify();
    return makeReply(reply, op, OTA_OK);
  }

  if (op == OP_ABORT && len == 1) {
    stop(true);
    Serial.println("[OTA] Aborted by the phone");
    return makeReply(reply, op, OTA_OK);
  }
  return makeReply(reply, op, OTA_ERR_STATE);
}

void otaPeerDisconnected(uint16_t peer) {
  // Revocation survives a contended mutex; no subsequent write can continue a
  // disconnected session merely because NimBLE reused its numeric handle.
  const uint32_t session = currentSession.load();
  if (session && ownerHandle.load() == peer) revokedSession = session;
  powerNotify();
  UpdateGuard guard;
  if (guard.locked) stopRevokedSession();
}

bool     otaActive() { return active || done; }
uint32_t otaReceived() { return received; }
uint32_t otaTotal() { return total; }

void otaTick() {
  UpdateGuard guard;
  if (!guard.locked) { powerWakeWithin(10); return; }
  stopRevokedSession();
  powerLock(PWR_LOCK_OTA, active || done);
  if (done) {
    if (millis() - doneMs >= OTA_REBOOT_MS) {
      nvsPersistAll();
      timersPersist();
      esp_restart();
      return;
    }
    powerWakeWithin(OTA_REBOOT_MS - (millis() - doneMs));
    return;
  }
  if (active) {
    if (millis() - lastChunkMs >= OTA_STALL_MS) {
      Serial.println("[OTA] Stalled - giving up");
      stop(true);
      powerLock(PWR_LOCK_OTA, false);
    } else {
      powerWakeWithin(500);  // keep the progress screen moving
    }
  }
}
