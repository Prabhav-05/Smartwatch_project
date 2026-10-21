# DIY Smartwatch — Software Design Doc

**Scope:** Adds notification forwarding, time sync, a multi-screen UI, button input, and weather to the existing RTC+OLED clock firmware. Written to hand off to a coding agent (or yourself) as the implementation spec — no full code included by design, just the architecture and contracts.

---

## 1. Hardware baseline (for context)

| Component | Notes |
|---|---|
| Seeed XIAO ESP32C3 | WiFi + BLE, LiPo charge management onboard |
| GoldenMorning OLED | Real panel is 128×96 (not the listed 128×64) — keep drawing within y = 0–95 |
| DS3231 RTC (no coin cell) | Always-on baseline, powered continuously by the main LiPo in the final build |
| WLY52535 450mAh LiPo | Main power source |
| 2N2222A + 1kΩ resistor + 1N4007 diode | Vibration motor driver — parts ready, not yet wired |
| I2C bus | SDA → D4 (GPIO6), SCL → D5 (GPIO7). OLED at `0x3C`, RTC at `0x68` |
| Button | **Not yet finalized** — see §7 |

---

## 2. Software architecture principle: non-blocking loop

The current firmware uses `delay(1000)` in `loop()`. That has to go before anything else here is built — a blocking delay stalls BLE writes and swallows button presses. Replace it with a `millis()`-based scheduler: each subsystem (clock render, button poll, BLE event check, weather fetch timer) tracks its own "last run" timestamp and only fires when its interval has elapsed. Nothing in this doc works correctly on top of a blocking loop.

---

## 3. Screen state machine

One state variable (`screenState`) drives what's rendered. A second variable (`previousScreen`) remembers what to return to after an interrupt.

| State | Enter trigger | Behavior while active | Exit trigger |
|---|---|---|---|
| `CLOCK` (home/default) | Boot, or return from another screen | Render time + date from DS3231, ~1x/sec | Button press → `WEATHER`. BLE notification → `NOTIFICATION` (save `previousScreen = CLOCK`) |
| `WEATHER` | Button press from `CLOCK` | Render cached temp + condition (no live fetch here — see §9) | Button press → `CLOCK`. BLE notification → `NOTIFICATION` (save `previousScreen = WEATHER`) |
| `NOTIFICATION` | BLE write callback fires | Render notification text; fire one motor pulse on entry only | Button press → back to `previousScreen`. OR timeout (~8s, tune to taste) → back to `previousScreen` |

`CLOCK` and `WEATHER` cycle between each other via button; `NOTIFICATION` is a temporary overlay on top of either.

---

## 4. BLE notification subsystem

**Roles:** ESP32 = BLE **peripheral** / GATT server (advertises). Android phone = BLE **central** (scans, connects, writes). This is the standard wearable role split.

**Library:** `NimBLE-Arduino` — lighter RAM footprint than the stock ESP32 BLE stack, matters on the C3's limited memory.

**GATT contract** (must match exactly between firmware and Android app):

| Element | Spec |
|---|---|
| Service UUID | Generate one random 128-bit UUID (any UUID v4 generator), hardcode it in both codebases |
| Characteristic UUID | One write characteristic, property = `WRITE` only (data flows phone → watch, nothing needs to flow back) |
| Payload format | Plain UTF-8 string, suggested `"AppName|Title"` — pick one delimiter and keep it consistent so the firmware can split source from message |
| Payload length | Default usable BLE MTU is ~20 bytes after ATT overhead. Either negotiate a larger MTU (both ESP32 and Android support up to ~247 bytes) or truncate the string on the Android side before writing |

**Callback behavior (ESP32 side):** On write — copy the string into a buffer, set `screenState = NOTIFICATION`, save `previousScreen`, record `notificationStartMillis = millis()`, fire one motor pulse. Keep the callback itself minimal; let the main loop handle rendering.

---

## 5. Vibration motor

Single pulse per notification, roughly 200–300ms — not a repeating buzz. Driven by the already-selected 2N2222A/1kΩ/1N4007 circuit. Confirm its GPIO doesn't collide with the I2C pins (D4/D5) or whichever pin the button ends up on.

---

## 6. Button input

One physical button, context-dependent meaning:

- If `screenState == NOTIFICATION` → press dismisses immediately, returns to `previousScreen`.
- Otherwise → press cycles `CLOCK ↔ WEATHER`.

**Debounce:** software debounce (require ~20–30ms of stable state before accepting the press) or a small hardware RC filter. The `Bounce2` Arduino library is a common shortcut if going the software route.

---

## 7. GPIO note — button pin (unresolved, verify before wiring)

The XIAO ESP32C3-specific safe/unsafe GPIO list was never fully worked out for this board (the earlier ESP8266 boot-strap-pin cautions don't apply here). From general ESP32-C3 knowledge: GPIO2, GPIO8, and GPIO9 (board silkscreen D0, D8, D9) are strapping/boot-related — GPIO9 is also the onboard BOOT button — so avoid reusing those for a new input. D1/D2/D3/D10 (GPIO3/4/5/10) are more likely safe candidates. **Confirm against Seeed's official XIAO ESP32C3 pinout/datasheet before soldering anything permanent** — consistent with the empirical-verification habit already used for the OLED resolution.

---

## 8. WiFi + NTP time sync

Fully independent of the BLE subsystem — its own schedule, its own connection.

- On boot (and optionally every few hours): connect to WiFi, call `configTime()` against an NTP pool (e.g. `pool.ntp.org`), then write the corrected time into the DS3231 via `rtc.adjust()`.
- Design intent (from earlier decisions): the DS3231 is the always-on baseline that guarantees the watch shows *something* sane even before WiFi ever connects. NTP is a correction layer, not the primary source. It only holds accurately without a coin cell because it will run continuously off the main LiPo in the final assembly.

---

## 9. Weather

- **Source:** Open-Meteo — free, no API key or signup. Reuse the WiFi connection already established for NTP rather than standing up a separate connection path.
- **Location:** hardcode lat/long for now. Optional upgrade later: one-time IP-geolocation lookup at first boot, persisted, if you want portability.
- **Refresh cadence:** fetch on a timer (e.g. every 15–30 min), not on every render. Cache the result in a couple of globals (`cachedTemp`, `cachedCondition`) that the `WEATHER` screen just reads.
- **Failure handling:** if a fetch fails, keep showing the last cached value rather than blanking the screen.

---

## 10. Android companion app

Two jobs:

1. **Notification capture** — a `NotificationListenerService`, filtered to whichever apps matter, extracting app name + title. This permission has no runtime dialog; the user enables it manually under **Settings → Notification access**. The app should detect if it's not granted and route the user there.
2. **BLE central role** — scan for the ESP32's advertised service UUID, connect, write `"AppName|Title"` to the characteristic whenever a new notification is captured. Android 12+ requires runtime `BLUETOOTH_SCAN` and `BLUETOOTH_CONNECT` permissions.

---

## 11. Data flow summary

- **Notification path:** Android phone —BLE write→ ESP32 → OLED popup + one vibration pulse
- **Time path:** NTP server (internet) —WiFi→ ESP32 → corrects DS3231
- **Screen cycling:** `CLOCK ↔ WEATHER` via button; `NOTIFICATION` interrupts either and returns to whichever was active

---

## 12. Open decisions to nail down before/while building

- [ ] Exact button GPIO pin (§7)
- [ ] Notification popup timeout duration (starting guess: 8s)
- [ ] BLE MTU negotiation vs. truncation for long titles
- [ ] Weather refresh interval (starting guess: 20 min)
- [ ] Whether WiFi stays connected continuously or wakes only for scheduled NTP/weather fetches (ties into the still-open power management item)

---

## 13. Suggested build order

1. Restructure `loop()` to non-blocking (`millis()`-based) — do this first, nothing else works reliably without it
2. Define the BLE GATT contract (UUIDs + payload format) — lock this before writing either side's code
3. Implement ESP32 BLE peripheral (NimBLE-Arduino); write callback sets state + buffers text
4. Wire and trigger the vibration motor from that callback
5. Implement the screen state machine (`CLOCK` / `WEATHER` / `NOTIFICATION`) with `previousScreen` tracking
6. Wire the button (pin per §7) with debounce; implement context-dependent press behavior
7. Add WiFi + NTP time sync (independent of everything above)
8. Add Open-Meteo weather fetch + caching + `WEATHER` screen render
9. Build the Android app: `NotificationListenerService` + BLE central write
10. End-to-end test: real notification triggers popup + vibration; button cycles `CLOCK`/`WEATHER`; weather updates on schedule; time stays accurate offline
