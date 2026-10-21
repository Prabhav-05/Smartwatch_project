#pragma once
#include <stdint.h>

// =============================================================================
// ble_notify.h — NimBLE-Arduino GATT server (BLE peripheral role)
// =============================================================================
// The watch advertises; the Android app (central) connects, writes text
// messages to the RX characteristic and subscribes to the TX characteristic
// for command bytes. See protocol_parse.h for both formats.
//
// Threading: NimBLE callbacks run on the BLE host task. They only copy the raw
// message into a FreeRTOS queue; bleProcessIncoming() (called from loop())
// parses and applies everything, so the display, RTC, NVS and screen state are
// only ever touched from the main task.
//
// UUIDs are defined in config.h — they must match the Android app exactly.

void bleSetup();

// Drain queued phone messages and apply them. Call every loop().
void bleProcessIncoming();

// Connection-edge work and periodic reports (steps). Call every loop().
void bleTick();

bool bleConnected();

// Before deep sleep: stop advertising and drop the link cleanly, so the phone
// notices at once (instead of after the supervision timeout).
void bleShutdown();

// Watch → phone. All no-ops while disconnected.
void bleSendCommand(uint8_t cmd);
void bleSendBattery(uint8_t pct, bool charging);
void bleSendSteps(uint32_t steps);
void bleSendWatchface(uint8_t style);
