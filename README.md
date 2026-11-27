# DIY Smartwatch

A DIY smartwatch built on the **Seeed XIAO ESP32C3**, with a 128 × 96 grayscale OLED, a Bluetooth companion for Android, and a printable case. See notifications, directions, and calendar events on your wrist, or use the watch offline for steps, timers, and games.

[Download the Android app and firmware](https://github.com/Prabhav-05/Smartwatch_project/releases/tag/build-2026-11-27) · [Build and pair](#quick-start) · [Watch gallery](#watch-gallery) · [Hardware](#hardware)

## Watch gallery

**Digital · Minimal · Classic · Bold** (left to right, top to bottom)

![Four firmware-rendered watch faces: Digital, Minimal, Classic, and Bold](firmware/preview/screens/watchfaces.png)

<details>
<summary>Always-on variants</summary>

![Low-brightness always-on variants of all four watch faces](firmware/preview/screens/aod-watchfaces.png)

</details>

<details>
<summary>Alerts, weather, steps, media, camera, and find phone</summary>

![Six watch pages showing alerts, weather, steps, media, camera, and find phone](firmware/preview/screens/pages.png)

</details>

<details>
<summary>Agenda, brightness, directions, and reminders</summary>

![Watch screens for agenda browsing and brightness settings](firmware/preview/screens/agenda_brightness.png)

![Turn-by-turn directions and notification, timer, and movement alerts](firmware/preview/screens/directions-alerts.png)

</details>

<details>
<summary>Arcade</summary>

![Games launcher and gameplay for Tilt Maze, Snake, and Flappy Bird](firmware/preview/screens/games.png)

</details>

The previews come from the firmware simulator and use demo data.

## Features

| Feature | Details |
|---|---|
| **Time** | Set by the phone over BLE on every connect and every 6 h. Kept through light and deep sleep. A DS3231 is optional. |
| **12-page UI** | Clock → Alerts → Agenda → Weather → Steps → Music → Timer → Stopwatch → Camera → Find phone → Games → Brightness. Bottom from Clock opens Brightness. Two buttons; double-press the top one to get home outside the arcade. |
| **Games** | Tilt Maze, wrapping Snake, and Flappy Bird run locally, with saved best times/scores. Calls and notifications pause play. See [game controls](docs/GAMES.md). |
| **Watchfaces** | 4 styles (Digital / Minimal / Classic / Bold), switchable on the watch or from the app |
| **Always-on display** | Smart / Always / Off, with an AOD design per watch face. Both AOD modes turn off after 10 minutes without physical movement; notification wakeups do not reset that timer. Smart also turns off during DND hours. Pixel shift against burn-in. |
| **Directions** | Google Maps' next turn on the watch face while you navigate: arrow, distance, instruction, ETA |
| **Agenda** | Today and tomorrow with full-day browsing, calendar selection, occurrence deduplication, atomic window updates and offline status. Hold top to browse. |
| **Brightness** | Last page: hold top +5, hold bottom −5; keep holding to repeat every 250 ms. Saved base with optional noon +15% / evening −20% schedule, smooth transitions and phone/watch sync. See [update details](docs/AGENDA_BRIGHTNESS_UPDATE.md). |
| **Timer, stopwatch, move reminder** | A countdown with presets, a stopwatch with tenths, and a "time to move" nudge after 50 min of sitting (daytime only) |
| **Gestures** | Flick your wrist out and back to dismiss a notification or skip a song |
| **Screen-flash alerts** | No vibration motor fitted, so notifications, calls and alerts flash the screen instead |
| **Bluetooth updates** | Install a new `firmware.bin` from the phone app, no cable |
| **Raise to wake** | Lights the screen when you turn your wrist to read it, and turns it off again when you lower it. It learns the position from your button presses. |
| **Notifications** | The Android app forwards WhatsApp, Gmail and other apps. Bursts are merged and DND is respected. Missed ones are held while the watch is away. |
| **Calls** | Incoming phone and WhatsApp calls show the caller full-screen. Answering ends the call flash. Contacts permission lets the app prefer saved names when the dialer supplies a number/contact URI; Phone permission supplies cellular call-state updates. Hold bottom to decline. Missed calls land in Alerts. |
| **Media / camera / find phone** | Now playing with play/pause and next, a remote shutter, and ring the phone |
| **Pedometer** | MPU6050 step counting with a daily goal. Steps only count in a steady walking rhythm, so typing and gestures don't add any. Tunable on recorded sessions ([docs/POWER.md](docs/POWER.md)). |
| **Weather** | The phone fetches it and pushes it to the watch every 30 min |
| **Battery** | Automatic light sleep, an event-driven firmware, and deep sleep when not worn. See [docs/POWER.md](docs/POWER.md). |
| **History** | The app charts the last 7 days of steps and 48 h of watch battery |
| **Android companion UI** | Today, Activity, Watch and Settings destinations; light/dark/system themes, optional wallpaper colors, organized device controls and adaptive layouts. See [redesign details](docs/ANDROID_UI_REDESIGN.md). |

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
├── mac/                          ← Optional macOS media companion
└── docs/
    ├── POWER.md      ← Battery life: research, design, measuring
    ├── WIRING.md     ← GPIO table + motor circuit
    ├── BLE_UUIDS.md  ← UUIDs + BLE protocol
    └── libraries.md  ← Build setup + tests
```

---

## Quick start

The [private release](https://github.com/Prabhav-05/Smartwatch_project/releases/tag/build-2026-11-27) contains these two files:

| Download | Use |
|---|---|
| `SmartWatchCompanion-1.4.0-debug.apk` | Install on Android 10 or newer. This is a debug build for sideloading. |
| `firmware.bin` | Update an already configured watch from **Watch → Firmware update** in the companion. For a first USB flash, use PlatformIO below. |

Access to the repository is required to download the files.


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

The build output is `firmware/.pio/build/xiao/firmware.bin` with the default PlatformIO build directory.

If the computer doesn't see the watch, hold **both buttons for 2 s** ("USB
mode") and try again. The USB port only works while the chip is awake.

### Step 2 — Build the Android app

1. Open `android/SmartWatchCompanion/` in Android Studio
2. Build and run on an Android 10+ phone, or run `./gradlew assembleDebug` with JDK 17 and Android SDK 34. The APK is at `app/build/outputs/apk/debug/app-debug.apk`.
3. Grant **Bluetooth** permissions when prompted
4. Go to **Settings → Notifications → Notification access** and enable **SmartWatch Companion**

### Step 3 — Pair

Open the companion and turn on Bluetooth. For first-time pairing, hold both watch buttons for two seconds to open the pairing window, then use **Watch → Connection** if the app hasn’t found the watch. Once connected, the app syncs time, weather, settings, and media.

Notification access enables forwarded notifications, media metadata, and directions. Grant calendar and camera access from the relevant feature screen if you use those features.

## Android and Mac companions

<p>
  <img src="docs/images/companion/today.png" width="28%" alt="Android Today dashboard with sample activity and battery levels">
  <img src="docs/images/companion/watch.png" width="28%" alt="Android Watch tab with device and display controls">
  <img src="docs/images/companion/settings-dark.png" width="28%" alt="Android Settings tab in dark mode">
</p>

These screenshots show the companion's redesign with sample data.

On Android, **Today** shows connection, activity, and weather. **Activity** shows history and goals. **Watch** has display, agenda, camera, connection, and firmware controls. **Settings** contains notification filters, quiet hours, weather location, and troubleshooting.

The optional macOS companion sends now-playing information and receives media controls. See [macOS setup](mac/README.md).

---

## Hardware

See the [wiring guide](docs/WIRING.md) and [printable case files](case/README.md).

<p>
  <img src="case/out/renders/assembled.png" width="44%" alt="Assembled 3D printed watch case rendering">
  <img src="case/out/renders/exploded.png" width="44%" alt="Exploded view of the watch case">
</p>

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
a notification popup, and so does a shake. Double-press the top button to return to the clock outside the arcade.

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
| Brightness | 70 % base; time-based schedule on | App → Display or watch's last page |
| AOD | Smart | App → Display |
| Deep sleep | still 30 min (10 min in DND hours) | `config.h` → `OFFWRIST_SLEEP_MS`, `NIGHT_SLEEP_MS` |
| Notification popup | 8 s | `config.h` → `NOTIFICATION_TIMEOUT_MS` |
| Weather refresh | 30 min while connected | `BleForegroundService.kt` |
