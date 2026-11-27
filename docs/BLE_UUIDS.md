# BLE UUIDs & Protocol

These UUIDs are **hardcoded** in both the ESP32 firmware (`config.h`) and the Android app (`WatchBleManager.kt`). They must match exactly.

| Role | UUID | Direction | Properties |
|---|---|---|---|
| **GATT Service** | `4fafc201-1fb5-459e-8fcc-c5c9c331914b` | — | — |
| **RX Characteristic** | `beb5483e-36e1-4688-b7f5-ea07361b26a8` | phone → watch | `WRITE` |
| **TX Characteristic** | `c0b8e722-1d54-47b2-859a-1dc4638794c4` | watch → phone | `NOTIFY` |
| **OTA Characteristic** | `b9f1c3a2-6e4d-4b8a-9f2c-1d3e5a7c9b01` | both | `WRITE` (encrypted) + `NOTIFY` — firmware updates, see below |

Device name advertised: `Prabhav's Smartwatch` (must also match `DEVICE_NAME` in `WatchBleManager.kt`).

The source of truth for the message format is
`firmware/smartwatch/protocol_parse.h` (firmware) and `WatchProtocol.kt`
(app). Keep both in sync.

## How they were generated

All UUIDs were generated with a UUID v4 generator (random). They are not registered with the Bluetooth SIG — fine for a private DIY device.

## Payload encoding

- Phone → watch: UTF-8 text `TAG|field|field…`. A `|` inside free text is
  replaced with `/` by the app, and the last field of a message swallows any
  extra `|`.
- The MTU is negotiated to **247 bytes**. The app caps a message at 240 bytes
  and never splits a UTF-8 character.
- Watch → phone: binary notifications whose first byte is a command code.

## Phone → watch (RX characteristic)

| Message | Meaning |
|---|---|
| `NOTIF\|app\|text` | Notification: popup, one buzz (bursts buzz once per 5 s), kept in the Alerts history (last 5). |
| `TIME\|utcEpochSec\|tzOffsetSec` | Sets the clock. Sent first on every connect, every 6 h, and on time or timezone changes. |
| `WX\|tempC\|icon\|isDay\|hiC\|loC\|humidity\|condition\|place` | Weather. `icon` is a `WeatherIcon` id (0 clear … 7 thunder). |
| `MEDIA\|artist\|title\|playing(0/1)` | Now playing. |
| `BATT\|pct\|charging(0/1)` | Phone battery (one alert on the watch at ≤ 15 %). |
| `CONFIG\|…` | All settings, see below. |
| `CAM\|state` | Remote camera state: 0 closed, 1 ready, 2 saved, 3 needs the user, 4 busy. |
| `PHONE\|ringing(0/1)` | Find-my-phone state. |
| `CALL\|1\|caller\|app` | Incoming call ringing (phone dialer, WhatsApp, …): full-screen on the watch. Not held while the watch is away. |
| `CALL\|0` | The call was answered, declined or ended. The watch also gives up after 60 s or on disconnect. |
| `NAV\|1\|distance\|instruction\|eta` | Google Maps' next maneuver: the clock page shows it (arrow from the instruction text). A new instruction wakes the screen. Distance-only updates come at most every 4 s. |
| `NAV\|0` | Navigation ended. The watch also drops it after 10 min without an update. |
| `AGENDA\|count` | Calendar: forget the old events; `count` EVT messages follow. |
| `EVT\|i\|start\|end\|allDay\|title\|place` | Event `i` (0–2), times in local epoch seconds. Sent on connect, every 30 min, and when the calendar changes. |
| `FIND\|` | "Here I am!" toast + 6 buzzes. |
| `VIB\|ms` | One buzz, 20–10000 ms. |
| `FINDBADGE\|` | 5 short buzzes. |
| `STEPS_RESET` | Zero today's steps. |
| `REQ\|` | The watch replies with steps, watchface and battery. |
| `PWR\|` | Bench testing: the watch replies with a power-stats packet (`[104, …]`, below). |
| `SIM\|raise`, `SIM\|press\|top`, `SIM\|hold\|bottom`, `SIM\|steps\|n` | Bench testing: act out a wrist raise, a button press or hold, or `n` steps. They run the same code as the real thing. |
| `App\|text` | Legacy notification from older app builds. `WEATHER\|lat\|lon` is ignored. |

### CONFIG fields

`CONFIG|lat|lon|timeout|goal|vib|bright|dnd|dndStart|dndEnd|units|watchface|aod`
— fields counted after the tag; older app builds send 11 and the rest come
back empty.

| # | Field | Range / values | Notes |
|---|---|---|---|
| 0 | latitude | float | unused by the watch (the phone fetches weather) |
| 1 | longitude | float | unused by the watch |
| 2 | screen timeout | 2000–60000 ms | bright time before dimming; AOD/off 2 s later |
| 3 | step goal | 500–65535 | |
| 4 | vibration | 0–100 % | |
| 5 | brightness | 0–100 % | mapped to SSD1327 contrast |
| 6 | DND enabled | `0` / `1` | the phone blocks notifications; the watch keeps the panel off and may deep-sleep in the window |
| 7 | DND start | `HH:MM` | |
| 8 | DND end | `HH:MM` | |
| 9 | units | `0` metric / `1` imperial | |
| 10 | watchface | 0–3 | DIGITAL / MINIMAL / CLASSIC / BOLD |
| 11 | AOD mode | 0–2 | OFF / SMART / ALWAYS |

> The firmware parser is covered by host unit tests (`firmware/test/`).

## Watch → phone (TX characteristic)

| Bytes | Meaning |
|---|---|
| `[1]` | Media: play/pause |
| `[2]` | Media: next track |
| `[3]` | Camera shutter |
| `[4]` | Open the phone camera |
| `[5]` / `[6]` | Ring / stop ringing the phone |
| `[7]` | Decline the ringing call (the app presses the call notification's Decline action) |
| `[100, pct, charging]` | Watch battery |
| `[101, steps LE uint32]` | Today's steps (at most every 30 s) |
| `[102]` | Sync request: send time + fresh weather |
| `[103, style]` | Watchface changed on the watch |
| `[104, …]` | Power stats, the reply to `PWR\|`. 20 bytes, little-endian: battery mV (u16), battery % (u8, 255 = unknown), uptime s (u32), screen-on s (u16), AOD min (u16), panel-off min (u16), loop passes (u32), effective connection interval in 1.25 ms units (u16). |

## Firmware updates (OTA characteristic)

Writes need the encrypted (bonded) link. All numbers little-endian.

| Write | Meaning |
|---|---|
| `[1][size u32]` | Start: the watch prepares its other app slot |
| `[2][offset u32][bytes…]` | A chunk; `offset` must be exactly what it has so far |
| `[3]` | End: ESP-IDF checks the whole image, sets it to boot, the watch restarts 1.5 s later |
| `[4]` | Abort |

Start, end and every error are answered with a notification
`[op, status, received u32]`. Status: 0 ok, 1 not started, 2 too big,
3 couldn't begin, 4 chunk missing, 5 write failed / not an ESP32-C3 image,
6 image check failed, 7 stalled. The app only sends `firmware.bin` (an app
image with ESP-IDF's app description), never `firmware.factory.bin`.

## Connection parameters

- **The phone** asks for BALANCED (30–50 ms) during bursts: the sync after
  connecting, or 3 or more queued writes. After 10 s it drops to LOW_POWER.
- **The watch** asks for 240–300 ms with latency 2 once the link has been
  quiet for 25 s, so its radio wakes about every 0.8 s. See
  [POWER.md](POWER.md).

## If you regenerate UUIDs

1. Use any UUID v4 generator: <https://www.uuidgenerator.net/>
2. Update the `BLE_*_UUID` macros in `firmware/smartwatch/config.h`
3. Update `SERVICE_UUID`, `CHAR_UUID`, `MEDIA_CHAR_UUID` in `WatchBleManager.kt`
4. Reflash firmware + reinstall the Android app.

## Protocol 2 agenda and brightness extensions (1.2.0)

Authenticated `HELLO|phone|2` receives `INFO|2|<8 hex build hash>|<capabilities>`.
Capability bit 16 enables atomic agenda windows; bit 32 enables brightness sync.
These supplement existing bits (1 receipts, 2 owner-bound OTA, 4 boot healthy,
8 authorized owner). Mutations use the existing `SEQ|id|payload` / `ACK|id|OK`
receipt path. The Mac media protocol is unchanged.

| Phone → watch payload | Meaning |
|---|---|
| `ABEGIN\|id\|day\|date\|offset\|total\|count\|allDayTotal\|utcStart\|utcEnd\|utcOffset` | Begin one day's window; day 0 today / 1 tomorrow, count ≤32. Date is the local calendar date represented as UTC midnight. UTC start/end delimit the actual local day, including 23/25-hour DST days. |
| `AITEM\|id\|index\|startUtc\|endUtc\|allDay\|identity\|startOffset\|endOffset\|title\|place` | Indexed occurrence, relative to this window; identity is CRC32 of its source UID + occurrence start, otherwise calendar/event/start. Event offsets are signed seconds. |
| `AEND\|id` | Commit only after every item validates and arrives. A partial or stale snapshot is rejected. |
| `ASTATE\|day\|status` | 1 missing calendar permission, 2 query failure. Retain last good cache. |
| `BGET` | Request the watch's persisted brightness state. |
| `BRIGHT\|revision\|base\|auto` | Base 0–100, auto 0/1. While a physical watch edit is pending, revision and values must acknowledge that exact edit. |

Snapshot IDs are increasing per connection; a new phone handshake resets transfer
ordering while retaining the live cache. Today and tomorrow stage independently.
The sender queues one continuation at a time, allowing calls to preempt. Legacy
AGENDA/EVT is used only when the capability is absent. A new app leaves CONFIG's
brightness field empty for a brightness-capable watch; BRIGHT owns that setting.

| Watch → phone bytes | Meaning |
|---|---|
| `[105, base, auto, pending, revision LE u32]` | Current saved brightness and any pending physical edit. |
| `[106, day, cursor LE u16, identity LE u32, startUtc LE u32, fetch]` | Browse selection/window request. Cursor 65535 focuses the next timed event. Identity/start preserve selection after edits. Fetch 0 records selection without sending a window; 1 requests it. |

Command 104 remains power statistics. Full-day totals fit unsigned 16-bit counts;
an excessive provider result is reported as a query failure, never silently cut.
