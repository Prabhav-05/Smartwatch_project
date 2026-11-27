#pragma once
#include <stdint.h>

// =============================================================================
// ble_notify.h — NimBLE-Arduino GATT server (BLE peripheral role)
// =============================================================================
// The watch advertises; the Android app (central) connects, writes text
// messages to the RX characteristic and subscribes to the TX characteristic
// for command bytes. The Mac companion app also connects to the same GATT
// service (same UUIDs) and sends HELLO|mac to identify itself.
// The watch also exposes a BLE HID Consumer Control service so the Mac can
// receive media keycodes (play/pause, next) natively without the companion app.
// See protocol_parse.h for both GATT message formats.
//
// Threading: NimBLE callbacks run on the BLE host task. They only copy the raw
// message into a FreeRTOS queue; bleProcessIncoming() (called from loop())
// parses and applies everything, so the display, RTC, NVS and screen state are
// only ever touched from the main task.
//
// UUIDs are defined in config.h — they must match the Android app exactly.

void bleSetup();
void bleOpenPairingWindow(); // hold both buttons: authorize owner enrollment for 2 min
bool blePairingWindowOpen();

// Drain queued phone/mac messages and apply them. Call every loop().
void bleProcessIncoming();

// Connection-edge work and periodic reports (steps). Call every loop().
void bleTick();

bool bleConnected();     // true when a phone peer is linked
bool bleConnectedMac();  // true when the Mac companion app is linked
bool bleConnectedAny();  // true when at least one peer (phone or Mac) is linked

// Before deep sleep: stop advertising and drop all links cleanly.
void bleShutdown();

// Watch → phone. All no-ops while disconnected.
// Media commands (CMD_PLAY_PAUSE, CMD_NEXT_TRACK) are also sent as HID
// Consumer Control keystrokes to the Mac when it is connected.
void bleSendCommand(uint8_t cmd);
void bleSendBattery(uint8_t pct, bool charging);
void bleSendSteps(uint32_t steps);
void bleSendWatchface(uint8_t style);

void bleSendBrightness();
void bleRequestAgenda(uint8_t day, uint16_t cursor, uint32_t identity = 0, uint32_t start = 0, bool fetch = true);
