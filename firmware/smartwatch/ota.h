#pragma once
#include <stddef.h>
#include <stdint.h>

// =============================================================================
// ota.h — firmware updates over Bluetooth
// =============================================================================
// The phone writes a firmware.bin to the OTA characteristic (only over the
// bonded, encrypted link):
//   [1][size u32]          START: erase as we go into the other app slot
//   [2][offset u32][bytes] DATA: must continue exactly where the last one ended
//   [3]                    END: ESP-IDF checks the image, then it boots next
//   [4]                    ABORT
// START, END and every error are answered with a notification
// [op, status (OtaStatus), bytes received u32]. Little-endian throughout.

enum OtaStatus : uint8_t {
  OTA_OK = 0,
  OTA_ERR_STATE = 1,   // DATA / END without START
  OTA_ERR_SIZE = 2,    // doesn't fit the app slot
  OTA_ERR_BEGIN = 3,
  OTA_ERR_OFFSET = 4,  // a chunk went missing
  OTA_ERR_WRITE = 5,   // flash write failed or not an ESP32-C3 image
  OTA_ERR_VERIFY = 6,  // the finished image failed ESP-IDF's check
  OTA_ERR_TIMEOUT = 7,
  OTA_ERR_OWNER = 8,
  OTA_ERR_BUSY = 9,
};

// From the BLE host task. Returns the length of `reply` to notify (0 = none).
void otaSetup();
size_t otaHandleWrite(uint16_t peer, const uint8_t *data, size_t len, uint8_t reply[6]);
void otaPeerDisconnected(uint16_t peer);
// Called by loop after setup; confirm only after ten continuously healthy seconds.
void otaConfirmBootHealth(bool healthy);
bool otaBootHealthy();

bool     otaActive();
uint32_t otaReceived();
uint32_t otaTotal();

// Every loop pass: reboot into the new firmware once it's in, give up on a
// stalled transfer.
void otaTick();
