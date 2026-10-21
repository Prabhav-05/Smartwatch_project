#include "ota.h"
#include "config.h"
#include "power.h"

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

static volatile bool     active = false;
static volatile bool     done = false;      // verified: reboot soon
static volatile uint32_t received = 0;
static volatile uint32_t total = 0;
static volatile uint32_t lastChunkMs = 0;
static uint32_t          doneMs = 0;
static esp_ota_handle_t  handle = 0;
static const esp_partition_t *target = nullptr;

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
  powerLock(PWR_LOCK_OTA, false);
}

size_t otaHandleWrite(const uint8_t *data, size_t len, uint8_t reply[6]) {
  if (!len) return 0;
  const uint8_t op = data[0];
  lastChunkMs = millis();

  if (op == OP_START && len >= 5) {
    if (active) stop(true);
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
    active = true;
    powerLock(PWR_LOCK_OTA, true);  // no light sleep mid-transfer
    powerNotify();                  // loop: show the progress screen
    Serial.printf("[OTA] Receiving %lu bytes into %s\n", (unsigned long)total, target->label);
    return makeReply(reply, op, OTA_OK);
  }

  if (op == OP_DATA && len > 5) {
    if (!active) return makeReply(reply, op, OTA_ERR_STATE);
    const uint32_t off = rd32(data + 1);
    const size_t n = len - 5;
    if (off != received || off + n > total) {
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
    return 0;  // the write response is the ack
  }

  if (op == OP_END) {
    if (!active || received != total) {
      stop(true);
      return makeReply(reply, op, OTA_ERR_STATE);
    }
    const esp_err_t end = esp_ota_end(handle);  // checks the whole image
    active = false;
    powerLock(PWR_LOCK_OTA, false);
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

  if (op == OP_ABORT) {
    stop(true);
    Serial.println("[OTA] Aborted by the phone");
    return makeReply(reply, op, OTA_OK);
  }
  return 0;
}

bool     otaActive() { return active || done; }
uint32_t otaReceived() { return received; }
uint32_t otaTotal() { return total; }

void otaTick() {
  if (done) {
    if (millis() - doneMs >= OTA_REBOOT_MS) {
      nvsPersistAll();  // steps and settings survive the restart
      esp_restart();
    }
    powerWakeWithin(OTA_REBOOT_MS);
    return;
  }
  if (active) {
    if (millis() - lastChunkMs >= OTA_STALL_MS) {
      Serial.println("[OTA] Stalled - giving up");
      stop(true);
    } else {
      powerWakeWithin(500);  // keep the progress screen moving
    }
  }
}
