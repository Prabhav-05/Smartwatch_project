# Potential Update: Mac BLE Media Remote

**Status:** Option 3 is implemented in `firmware/smartwatch/ble_notify.cpp` and
`mac/SmartWatchMac/`. See `mac/README.md` for build instructions and regression
tests. The implementation selects one media destination and transport per button
press. The Mac app uses AppleScript only as a fallback, identifies the watch
without relying on generic HID advertisements, and bounds metadata messages.
Live Bluetooth and physical-button verification remains a hardware test.

## Idea
Use the watch as a media remote for the Mac — see what's playing and skip tracks,
just like the existing Music page does for the Android phone.

## Constraint
The XIAO ESP32C3 has **BLE only** (no classic Bluetooth), so AVRCP is off the table.
All communication must go over BLE.

## Options

### Option 1 — BLE HID Consumer Control (firmware only, no Mac app)
- Add a standard BLE HID Consumer Control service alongside the existing GATT server
- Mac pairs with the watch natively (no driver / app needed)
- Button presses on the Music page send HID media keycodes to the Mac (play/pause, next, previous)
- ✅ Works with any Mac app (Spotify, Apple Music, YouTube, etc.)
- ❌ No "Now Playing" display on the watch — the Music page would stay blank / show phone state

### Option 2 — Mac Companion App (full two-way)
- Small Swift menubar app on Mac
- Connects to the watch's existing GATT service (same custom UUIDs as the Android app)
- Reads Mac Now Playing via `NowPlayingService` / MediaPlayer framework
- Pushes `MEDIA|artist|title|playing` messages in the exact same format the Android app uses
- ✅ Song title, artist, playback state shown on the watch display
- ✅ Watch buttons control Mac media
- ❌ Requires building a Swift Mac app

### Option 3 — Both (recommended)
- HID service for reliable blind-control (no Mac app dependency)
- Mac companion app for full Now Playing display
- Two concurrent BLE connections (phone + Mac) — the C3 handles this fine with NimBLE

## Architecture (Option 3)
```
Android phone ──── GATT (custom UUIDs) ──────────┐
                                                   Watch (ESP32C3)
Mac ──────────── GATT (custom UUIDs, Mac app) ───┤
Mac ──────────── HID Consumer Control ────────────┘
```

## Firmware changes needed
- Bump `CONFIG_BT_NIMBLE_MAX_CONNECTIONS` to 3 (already the default)
- Add NimBLE HID service (Consumer Control report descriptor: play/pause, next, previous, volume)
- Track which peer is the phone vs Mac (by service discovery or a handshake message)
- Route Music page button actions to the correct BLE connection

## Mac app changes needed (Option 2 / 3)
- Swift menubar app (~300-400 lines)
- `NowPlayingService` or `MRMediaRemoteGetNowPlayingInfo()` for media state
- BLE Central role connecting to the watch's existing GATT service
- Send `MEDIA|` messages; receive watch button commands (`CMD_PLAY_PAUSE`, `CMD_NEXT_TRACK`)

## Effort estimate
| Option | Firmware | Mac app | Total |
|--------|----------|---------|-------|
| HID only | ~200 lines | none | Small |
| Mac app only | none | ~400 lines | Medium |
| Both | ~200 lines | ~400 lines | Medium |
