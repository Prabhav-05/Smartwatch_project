#include "ota_shim/Arduino.h"
#include "ota_shim/esp_ota_ops.h"
#include "../smartwatch/ota.h"
#include "../smartwatch/power.h"
#include <assert.h>
#include <stdio.h>
#include <string>
#include <thread>

TestSerial Serial;
bool otaTestFailTake = false;
static uint32_t clockMs = 0;
static int begins = 0, aborts = 0, writes = 0, bootChanges = 0, validations = 0, rollbacks = 0;
static bool failWrite = false, failEnd = false, failValidation = true, lockHeld = false;
static std::string restartOrder;
static esp_partition_t partition{4096, "ota_1", 0x11};
static esp_ota_img_states_t imageState = ESP_OTA_IMG_PENDING_VERIFY;
uint32_t millis() { return clockMs; }
void esp_restart() { restartOrder += "restart"; }
void nvsPersistAll() { restartOrder += "nvs,"; }
void timersPersist() { restartOrder += "timer,"; }
void powerNotify() {}
void powerWakeWithin(uint32_t) {}
void powerLock(PowerLock lock, bool hold) { assert(lock == PWR_LOCK_OTA); lockHeld = hold; }
const esp_partition_t *esp_ota_get_running_partition() { return &partition; }
esp_err_t esp_ota_get_state_partition(const esp_partition_t *, esp_ota_img_states_t *state) { *state = imageState; return ESP_OK; }
esp_err_t esp_ota_mark_app_valid_cancel_rollback() {
  ++validations;
  if (failValidation) return ESP_FAIL;
  imageState = ESP_OTA_IMG_VALID; return ESP_OK;
}
esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot() { ++rollbacks; return ESP_OK; }
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *) { return &partition; }
esp_err_t esp_ota_begin(const esp_partition_t *, size_t, esp_ota_handle_t *handle) { *handle = ++begins; return ESP_OK; }
esp_err_t esp_ota_abort(esp_ota_handle_t) { ++aborts; return ESP_OK; }
esp_err_t esp_ota_write(esp_ota_handle_t, const void *, size_t) { ++writes; return failWrite ? ESP_FAIL : ESP_OK; }
esp_err_t esp_ota_end(esp_ota_handle_t) { return failEnd ? ESP_FAIL : ESP_OK; }
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *) { ++bootChanges; return ESP_OK; }
const char *esp_err_to_name(esp_err_t) { return "test error"; }

static uint8_t start[5] = {1, 4, 0, 0, 0}, data[9] = {2, 0, 0, 0, 0, 0xe9, 1, 2, 3};
static uint8_t end[1] = {3}, abortOp[1] = {4};
static int command(uint16_t peer, const uint8_t *bytes, size_t count) {
  uint8_t reply[6]{};
  const size_t size = otaHandleWrite(peer, bytes, count, reply);
  return size ? reply[1] : -1;
}

int main(int argc, char **) {
  otaSetup();
  if (argc > 1) {
    otaConfirmBootHealth(false);
    clockMs = 59999; otaConfirmBootHealth(false);
    assert(rollbacks == 0 && !otaBootHealthy());
    clockMs = 60000; otaConfirmBootHealth(false);
    assert(rollbacks == 1 && validations == 0 && !otaBootHealthy());
    puts("OTA failed-health deadline rollback test passed."); return 0;
  }
  otaConfirmBootHealth(true);
  clockMs = 9999; otaConfirmBootHealth(true); assert(validations == 0);
  clockMs = 10000; otaConfirmBootHealth(false);
  clockMs = 20000; otaConfirmBootHealth(true);
  clockMs = 29999; otaConfirmBootHealth(true); assert(validations == 0);
  clockMs = 30000; otaConfirmBootHealth(true); assert(validations == 1 && !otaBootHealthy());
  failValidation = false;
  clockMs = 30001; otaConfirmBootHealth(true); assert(validations == 2 && otaBootHealthy());

  assert(command(1, end, 1) == OTA_ERR_STATE);
  int result1 = -1, result2 = -1;
  std::thread one([&] { result1 = command(21, start, 5); });
  std::thread two([&] { result2 = command(22, start, 5); });
  one.join(); two.join();
  assert(begins == 1);
  const uint16_t owner = result1 == OTA_OK ? 21 : 22, other = owner == 21 ? 22 : 21;
  assert((result1 == OTA_OK && result2 == OTA_ERR_OWNER) || (result2 == OTA_OK && result1 == OTA_ERR_OWNER));
  assert(command(owner, start, 5) == OTA_ERR_BUSY && begins == 1);
  assert(command(other, abortOp, 1) == OTA_ERR_OWNER && aborts == 0);
  otaPeerDisconnected(other); assert(otaActive());
  uint8_t malformed[1] = {2};
  assert(command(owner, malformed, 1) == OTA_ERR_STATE && otaActive());
  otaTick(); assert(lockHeld);
  assert(command(owner, data, 9) == -1 && otaReceived() == 4 && writes == 1);
  otaPeerDisconnected(owner); assert(!otaActive() && aborts == 1);
  otaTick(); assert(!lockHeld);

  assert(command(1, start, 5) == OTA_OK);
  otaTestFailTake = true; otaPeerDisconnected(1); otaTestFailTake = false;
  assert(command(1, data, 9) == OTA_ERR_STATE && !otaActive() && writes == 1);

  assert(command(1, start, 5) == OTA_OK);
  uint8_t badOffset[9] = {2, 0xff, 0xff, 0xff, 0xff, 0, 1, 2, 3};
  assert(command(1, badOffset, 9) == OTA_ERR_OFFSET && !otaActive() && writes == 1);
  assert(command(1, start, 5) == OTA_OK);
  failWrite = true;
  assert(command(1, data, 9) == OTA_ERR_WRITE && !otaActive()); failWrite = false;
  assert(command(1, start, 5) == OTA_OK);
  assert(command(1, end, 1) == OTA_ERR_STATE && !otaActive() && bootChanges == 0);
  assert(command(1, start, 5) == OTA_OK);
  assert(command(1, data, 9) == -1);
  failEnd = true;
  assert(command(1, end, 1) == OTA_ERR_VERIFY && !otaActive() && bootChanges == 0); failEnd = false;

  clockMs = UINT32_MAX - 100;
  assert(command(1, start, 5) == OTA_OK);
  clockMs += 29999; otaTick(); assert(otaActive());
  ++clockMs; otaTick(); assert(!otaActive() && !lockHeld);
  assert(command(1, start, 5) == OTA_OK);
  assert(command(1, data, 9) == -1 && command(1, end, 1) == OTA_OK && bootChanges == 1);
  otaTick(); assert(lockHeld && restartOrder.empty());
  clockMs += 1499; otaTick(); assert(restartOrder.empty());
  ++clockMs; otaTick(); assert(restartOrder == "nvs,timer,restart");
  puts("OTA synchronization, owner, malformed transfer, stall, checkpoint and deferred-health tests passed.");
}
