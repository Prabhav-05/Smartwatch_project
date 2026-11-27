// SmartWatch Mac Companion
// ========================
// A lightweight Swift menubar app that connects to "Prabhav's Smartwatch"
// over BLE and:
//   • Sends MEDIA|artist|title|playing(0/1) from the system Now Playing info
//   • Receives CMD_PLAY_PAUSE / CMD_NEXT_TRACK and routes them to the system
//   • Sends HELLO|mac|2 after notification subscription so the watch firmware
//     identifies this peer as the Mac companion (not an Android phone)
//
// BLE connection strategy (matches Android app):
//   • On launch: scan for the watch by name + service UUID
//   • On connect: subscribe, write HELLO|mac|2, wait for INFO|2 before media sync
//   • On disconnect: immediate aggressive re-scan for 2 min, then periodic scan
//   • Uses CBCentralManager with state-restoration so reconnects happen
//     even when the app is in the background
//
// Build from the repo root: sh mac/build.sh (Apple Command Line Tools required).
// Required entitlements: com.apple.security.bluetooth-client = YES
// Info.plist key: NSBluetoothAlwaysUsageDescription
//
// Usage (HID):  the watch firmware also exposes a HID Consumer Control service;
//   macOS pairs with it for reliable blind-control even without this app.
//   This app adds the Now Playing display on the watch face.

import Foundation

// Entry point — used by SmartWatchMacApp.swift (@main)
