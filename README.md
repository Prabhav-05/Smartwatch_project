# DIY Smartwatch

A complete open-source DIY smartwatch built on the **Seeed XIAO ESP32C3**. It
forwards notifications over Bluetooth LE, gets time and weather from the
phone, controls media, and counts steps. It sleeps between events, so a
450 mAh battery lasts days instead of hours.

## Features

| Feature | Details |
|---|---|
| **Time** | Set by the phone over BLE on every connect and every 6 h. Kept through light and deep sleep. A DS3231 is optional. |
| **10-page UI** | Clock → Alerts → Agenda → Weather → Steps → Music → Timer → Stopwatch → Camera → Find phone. Two buttons; double-press the top one to get home. |
| **Watchfaces** | 4 styles (Digital / Minimal / Classic / Bold), switchable on the watch or from the app |
| **Always-on display** | Smart / Always / Off, with an AOD design per watch face. Smart turns the panel off at night (the DND window) and when the watch lies still. Pixel shift against burn-in. |
| **Directions** | Google Maps' next turn on the watch face while you navigate: arrow, distance, instruction, ETA |
| **Agenda** | Your next calendar events, from the phone's calendars |
| **Timer, stopwatch, move reminder** | A countdown with presets, a stopwatch with tenths, and a "time to move" nudge after 50 min of sitting (daytime only) |
| **Gestures** | Flick your wrist out and back to dismiss a notification or skip a song |
| **Screen-flash alerts** | No vibration motor fitted, so notifications, calls and alerts flash the screen instead |
| **Bluetooth updates** | Install a new `firmware.bin` from the phone app, no cable |
| **Raise to wake** | Lights the screen when you turn your wrist to read it, and turns it off again when you lower it. It learns the position from your button presses. |
| **Notifications** | The Android app forwards WhatsApp, Gmail and other apps. Bursts are merged and DND is respected. Missed ones are held while the watch is away. |
| **Calls** | Incoming phone and WhatsApp calls show the caller full-screen. Hold the bottom button to decline. Missed calls land in Alerts. |
| **Media / camera / find phone** | Now playing with play/pause and next, a remote shutter, and ring the phone |
| **Pedometer** | MPU6050 step counting with a daily goal. Steps only count in a steady walking rhythm, so typing and gestures don't add any. Tunable on recorded sessions ([docs/POWER.md](docs/POWER.md)). |
| **Weather** | The phone fetches it and pushes it to the watch every 30 min |
| **Battery** | Automatic light sleep, an event-driven firmware, and deep sleep when not worn. See [docs/POWER.md](docs/POWER.md). |
| **History** | The app charts the last 7 days of steps and 48 h of watch battery |

---

## Project Structure

```
Smartwatch project/
├── firmware/
│   ├── platformio.ini            ← Build here (env:xiao = light sleep on)
│   ├── smartwatch/               ← The sketch (also opens in Arduino IDE)
│   │   ├── smartwatch.ino        ← setup() / event-driven loop()
│   │   ├── config.h              ← Pins, timings, power tuning
│   │   ├── power.h/cpp           ← Sleep scheduling, light + deep sleep
│   │   ├── ble_notify.h/cpp      ← NimBLE GATT server + connection tuning
│   │   ├── protocol_parse.h      ← Pure, host-testable protocol helpers
│   │   ├── display.h/cpp         ← U8g2 SSD1327 wrapper, dim/AOD states
│   │   ├── gfx.h/cpp, icons.*    ← 4-bit grayscale compositor + icons
│   │   ├── screen.h/cpp          ← Pages, popups, layouts
│   │   ├── motion.h/cpp          ← MPU6050 FIFO, steps, raise to wake
│   │   ├── button.h/cpp          ← Interrupt-driven buttons
│   │   ├── motor.h/cpp           ← Non-blocking vibration (pulse/pattern)
│   │   ├── battery.h/cpp         ← Battery %, charging, saver, alerts
│   │   ├── clock.h/cpp           ← Phone-synced time (+ optional DS3231)
│   │   └── notifications.*, phone_data.*
│   ├── test/                     ← Host unit tests (make test)
│   └── preview/                  ← Render every screen to PNG on a PC
├── android/SmartWatchCompanion/  ← Open this in Android Studio
├── case/                         ← Parametric CadQuery case
└── docs/
    ├── POWER.md      ← Battery life: research, design, measuring
    ├── WIRING.md     ← GPIO table + motor circuit
    ├── BLE_UUIDS.md  ← UUIDs + BLE protocol
    └── libraries.md  ← Build setup + tests
```

---

## Quick Start

### Step 1 — Build and flash the firmware

The firmware builds with **PlatformIO**: either the VS Code extension, or
`pip install platformio` for the command line. That build turns on ESP-IDF's
automatic light sleep, which the Arduino IDE's prebuilt ESP32 core can't do
(see [docs/libraries.md](docs/libraries.md)).

```bash
cd firmware
pio run -e xiao -t upload     # first build recompiles the Arduino core: be patient
pio device monitor            # serial log, 115200
```

If the computer doesn't see the watch, hold **both buttons for 2 s** ("USB
mode") and try again. The USB port only works while the chip is awake.

### Step 2 — Build the Android app

1. Open `android/SmartWatchCompanion/` in Android Studio
2. Build → Run on your Android 10+ phone
3. Grant **Bluetooth** permissions when prompted
4. Go to **Settings → Notifications → Notification access** and enable **SmartWatch Companion**

### Step 3 — Pair

The app finds the watch on its own. Once it's connected, it pushes the time,
weather, settings and media to the watch.

---

## Hardware

See [docs/WIRING.md](docs/WIRING.md) for full circuit details.

| Component | Connection |
|---|---|
| OLED SSD1327 128×96 | I2C: SDA=D4, SCL=D5 (0x3C) |
| MPU6050 | I2C (0x68, AD0 unconnected), INT → D3 (GPIO5) |
| Top button | D10 (GPIO10) → GND |
| Bottom button | D0 (GPIO2) → GND; also wakes the watch from deep sleep |
| Battery ADC | D1 (GPIO3), 2:1 divider |
| Motor driver | D7 (GPIO20) → 1kΩ → 2N2222A base. Not fitted at the moment: `MOTOR_ENABLED 0` in `config.h` |
| DS3231 RTC | optional, I2C (0x68); set `USE_DS3231` 1 and tie the MPU's AD0 to 3.3V (0x69) |

---

## Buttons

| | Press | Hold |
|---|---|---|
| **Top** | next page | the page's action (watchface, refresh weather, play/pause, shutter, ring phone…) |
| **Bottom** | previous page | back to the clock (on Music: next track) |
| **Both** | — | 2 s: USB mode (stays awake 10 min for flashing) |

When the screen is asleep, the first press only wakes it. Any press dismisses
a notification popup, and so does a shake.

---

## BLE Protocol

The phone writes `TAG|field|…` text messages (NOTIF, TIME, WX, MEDIA, BATT,
CONFIG, …). The watch notifies binary command bytes back. See
`firmware/smartwatch/protocol_parse.h` (the source of truth) and
[docs/BLE_UUIDS.md](docs/BLE_UUIDS.md).

---

## Tests

```bash
make -C firmware/test test                                  # pure firmware logic
make -C firmware/preview                                    # screens → PNG
cd android/SmartWatchCompanion && ./gradlew testDebugUnitTest  # Android JVM tests
```

---

## Defaults

| Item | Default | Where to change |
|---|---|---|
| Screen | 5 s bright, 2 s dim, then AOD/off | App → Screen timeout (`DEFAULT_DISPLAY_DIM_TIMEOUT_MS`) |
| Brightness | 70 % | App → Display |
| AOD | Smart | App → Display |
| Deep sleep | still 30 min (10 min in DND hours) | `config.h` → `OFFWRIST_SLEEP_MS`, `NIGHT_SLEEP_MS` |
| Notification popup | 8 s | `config.h` → `NOTIFICATION_TIMEOUT_MS` |
| Weather refresh | 30 min while connected | `BleForegroundService.kt` |
