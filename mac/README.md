# SmartWatch Mac Companion

A lightweight macOS menubar app that connects to the DIY Smartwatch over BLE and shows **Now Playing** info on the watch face — just like the Android app.

## Features

- **Now Playing display** on the watch Music page (title + artist + play state)
- **Watch buttons → Mac media control** (play/pause, next track via GATT)
- **HID Consumer Control** is also baked into the firmware, so even without this app the watch buttons send real media keycodes to the Mac (no driver needed)
- **Seamless reconnect** — same aggressive Phase 1 / Phase 2 strategy as the Android app: reconnects in seconds

## How it works

```
Mac companion app ──── GATT (custom UUIDs, same as Android) ──┐
                                                               Watch (ESP32C3)
Mac (paired via System Settings) ──── HID Consumer Control ───┘
Android phone ─────── GATT (custom UUIDs) ─────────────────────┘
```

After service discovery and notification subscription, the app sends
`HELLO|mac|2`. It shows ready only after that encrypted write succeeds and the
watch replies `INFO|2|<8-hex-build-id>|<capability-flags>`, including owner
authorization support. Older firmware requires an update; it cannot silently
become ready. This lets the watch route media commands to an identified peer.

Each media button uses one destination and transport. With the companion connected,
the watch sends GATT commands; HID is used when the Mac is connected without the
companion. The app sends a system media command and uses AppleScript only if that
command is rejected or unavailable. AppleScript targets the player associated with
the displayed track. Playing apps take priority over paused apps, with system Now
Playing information used to resolve multiple active players.

Discovery accepts the watch's custom service, exact name, or saved identifier;
the generic HID service alone does not identify a watch. The identifier is saved
after the watch confirms identification. The menu distinguishes connecting,
discovery, pairing, ready and timeout states.
`MEDIA|artist|title|playing` messages are bounded to 240 UTF-8 bytes or the current
write limit, whichever is smaller, preserving the playback-state field.

## Build & Launch

### Command Line Build

From the repository root, using the installed Apple Command Line Tools:

```bash
sh mac/build.sh
open mac/build/SmartWatchMac.app
```

The script copies the source plist, compiles with warnings as errors, ad-hoc
signs and verifies the bundle. An optional first argument sets a different
output path, such as `/tmp/SmartWatchMac.app`; existing installed bundles are
not overwritten by the default build. Set `DEVELOPER_DIR` explicitly to use
another installed Apple SDK. This local signing does not notarize a public
release. Add the built app to **System Settings > General > Login Items** if
you want it to start when you sign in.

### Entitlements

| Entitlement | Why |
|---|---|
| `com.apple.security.bluetooth-client` | CoreBluetooth central role |
| `com.apple.security.cs.disable-library-validation` | `dlopen` of `MRMediaRemote.framework` (private) |
| App Sandbox: **OFF** | Required for private framework access |

## Usage

- The app runs as a **menubar icon** (no Dock icon).
- Icon shows a watch with radio waves when connected, slashed when not.
- The menu shows the current track while playing.
- Allow Bluetooth access and the system pairing prompt. For a new owner, hold
  both watch buttons to open its physical pairing window, then connect.
- Automation permission is needed for AppleScript fallback controls and player
  metadata. A denied or unavailable provider cannot block the other provider.
- Quit from the menu or with ⌘Q.

## HID pairing (one-time)

The first time the watch advertises its HID service, macOS will prompt to pair. After pairing:
- Play/pause, next track work from the Music page on the watch
- This works **even when the Mac app is not running**

## Firmware changes

The firmware (`ble_notify.cpp`) was updated to:
1. Add a `NimBLEHIDDevice` Consumer Control service (HID report descriptor for play/pause, next, prev)
2. Track up to 3 simultaneous peers (phone, Mac companion, HID)
3. Route media commands to the selected source over GATT or HID, once per command
4. Identify authorized peers via the protocol 2 HELLO/INFO handshake

GATT writes have a bounded deadline. A failed or missing callback disconnects
before another write can reuse its acknowledgement slot; reconnect retries
identification and sends only the latest media state. Media refreshes keep one
request in flight and one pending refresh. Each AppleScript query has a
two-second timeout, and private MediaRemote callbacks have a one-second
deadline with late replies ignored. Controls use a separate queue so metadata
polling cannot hold up an action. Routine logs omit track and artist content.

## Regression tests

From the repository root:

```bash
DEVELOPER_DIR=/Library/Developer/CommandLineTools make -C mac/test test
```

These tests cover command fallback, active-player selection, watch identity,
Unicode byte limits, handshake ordering, obsolete connection generations,
coalesced refreshes and duplicate provider completion. Live pairing, permission
denial, reconnect, provider hangs and physical buttons still require a watch
and a Mac playback session. Private MediaRemote availability is not guaranteed
by Apple; the independent AppleScript path remains necessary.
