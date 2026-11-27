# Software and battery audit — 2026-10-31

## Result and confidence

The reported runtime is approximately **18 hours with Smart AOD**. For the stated
450 mAh cell, that corresponds to about **25 mA average**, assuming the full rated
capacity is actually available. This is a calculation from the report, not a
current measurement. A reduced-capacity cell or inaccurate percentage curve could
change that inference.

I reviewed the firmware's main loop, sleep/USB policy, ADC/charging estimation,
MPU/FIFO/gesture handling, OLED compositor and AOD, buttons, timers, notifications,
BLE ownership/queues/connection parameters, OTA, retained data and NVS; the
Android BLE/service/media/history paths; Mac BLE/media paths; existing diagnostics
and regression tests. This is a source/bench audit, not a proof that every possible
software defect has been excluded. Existing uncommitted work was preserved.

Two battery-related software faults are fixed in source and the built firmware,
which was installed on the watch after explicit approval. **Their contribution to the reported 18-hour runtime is not yet
measured.** There is also a motion-interrupt hardware fault confirmed live.
Changing the MCU or buying a bigger battery is not the first step.

## Prioritized findings

| ID / severity | Evidence and failure | Status / fix |
|---|---|---|
| B01 / High | `battery.cpp` compared a fast raw voltage reading against a slow EMA. A battery recovering after the OLED dims can exceed that stale baseline by 40 mV. Each detection renewed a 120-second USB awake window. Separately, `power.cpp` used the voltage-derived `watchCharging` flag as an unconditional awake lock. A 12 mV/min rebound could renew that estimate for three minutes, defeating automatic light sleep. | **Fixed and installed.** Charging estimates no longer control the USB awake lock. Discovery uses adjacent valid samples at a stable OLED load, ignores settling/gaps, grants only 10 seconds and has a two-minute cooldown. Actual USB host detection, boot grace and deliberate USB mode remain. Voltage alone still cannot reliably identify wall charging. |
| B02 / Medium | `countStep()` and incoming state changes mark the UI dirty. `renderCurrentScreen()` previously honored every dirty flag in AOD, despite the documented once-a-minute policy. Steps can change visible AOD pixels; unchanged metadata still wastes composition CPU, although changed-row output already suppresses identical I2C writes. | **Fixed and installed.** Background changes coalesce until the next AOD minute. Entry, panel recovery and explicit face selection refresh immediately. Dirty requests are consumed so the main loop cannot spin. Latest state appears immediately on normal wake. |
| B03 / High hardware finding | Live serial `m`: MPU at 0x68 answers correctly, but **GPIO5 stays HIGH regardless of interrupt polarity**, with zero interrupts. This repeats prior recorded failures. | **Not a software repair.** Verify the physical MPU **INT** connection to XIAO D3/GPIO5, including whether it was attached to XDA/XCL or a supply instead. Firmware already disables the bad interrupt and polls once/second while still. Movement cannot wake deep sleep in this state; the bottom button can. Do not assume this fault alone explains 25 mA. |
| B04 / Measurement gap | `[Power] light sleep on` means `esp_pm_configure` succeeded; it does not measure sleep residency. USB deliberately holds the CPU awake. Opening the USB serial session reset the watch on this Mac, so those snapshots cannot establish overnight uptime or discharge rate. | Added render count and actual application lock flags to power diagnostics. Measure unplugged current and runtime; use a profiling build if a lock/residency breakdown is needed. |
| F01 / Medium | `motion.cpp` chooses still/active FIFO cadence using magnitude deviation (`lastWornMotionMs`), while the newer physical-stillness tracker detects vector changes. A slow rotation can change orientation without changing acceleration magnitude, leaving the driver on slow batches: up to 4 s with INT or 1 s with the current broken wire. Old raises are discarded after 1 s. | Remaining gesture responsiveness fault. Use the physical movement tracker consistently for batching, then replay real raises/walks/desk work before changing thresholds. |
| F02 / Medium | `phone_data.cpp::weatherAgeMinutes()` returns zero if local time moves backward behind the receive timestamp. The stored epoch is a local-time pseudo epoch, so timezone/manual-time changes can make stale weather appear fresh. | Remaining data fault. Use monotonic age while awake and retained UTC timestamps across restarts. Test backward clock changes and timezone transitions. |
| F03 / Medium | Firmware step day tags are `month*100+day`; `nvsPersistAll`/`nvsLoadAll` omit the year. A cold restart on the same month/day in another year can restore stale steps. Offline intervening days also have no watch-side history. | Remaining persistence limitation. Store full dates with schema migration; document that only today's counter is retained. |
| F04 / Medium | Android `HistoryCard` creates a point at the current time from the last stored battery value whenever the connection says Connected. A fresh battery packet is not required. `BatteryLine` joins samples across offline gaps. | Remaining measurement/display fault. Store receive timestamps and plot only real readings, with explicit gaps. Do not use the chart as proof of a measured flat discharge. |
| F05 / Medium | `timers.cpp` keeps a running stopwatch or countdown out of deep sleep indefinitely. Paused countdowns are already saved correctly; a stopped stopwatch's accumulated time is not persisted by `timersPersist`. | Existing tradeoff with battery consequences. A future change needs retained stopwatch time and a timed deep-sleep wake for countdown deadlines; simply removing `timersBusy()` would lose alarms. |
| F06 / Medium | `otaConfirmBootHealth` requires both panel and fresh motion samples. A disconnected sensor can reject an otherwise bootable pending image. That is deliberate fail-safe behavior but makes hardware degradation an update-recovery risk. | Existing policy; do not weaken silently. Define required versus optional hardware health and keep USB recovery available. Transfer ownership/race/error regressions pass. |
| F07 / Low–Medium | Android lint passes with **107 warnings and no errors**, including an obsolete Compose custom-check registry whose checks are skipped. Passing lint therefore does not mean every Compose check ran. | Remaining build-tool compatibility work. Upgrade the lint/AGP/Compose tool combination together; avoid treating the warning count as 107 confirmed runtime faults. |

## Live device evidence

Recorded in `diagnostics/power-audit-2026-10-31/baseline-device.jsonl`:

- PM/light sleep configuration enabled, CPU range 40–80 MHz.
- OLED at 0x3C and MPU6050 at 0x68 respond; actual transfer checks pass.
- Saved brightness **10%**, motor disabled, no DS3231 configured.
- MPU interrupt stuck HIGH; fallback polling active.
- Battery ADC reads approximately 3.81–3.83 V while attached to this Mac.
- Two encrypted/bonded BLE links appeared and the deferred boot-health check passed.

These readings are from USB power and do not establish battery-only current,
capacity, charging accuracy, or new-firmware runtime. The source includes
slow BLE idle parameters, gyro standby, FIFO batching, changed-row OLED output,
short display timeouts, ten-minute stillness AOD cutoff and off-wrist deep sleep;
those earlier optimizations were already present, not new fixes from this audit.

## Comparison with published watches

| Reference | Documented behavior | Implication for this project |
|---|---|---|
| Bangle.js 2 | Nordic nRF52840 plus an always-on memory LCD. Published idle current is 0.3 mA at 12.5 Hz accelerometer polling or 0.15 mA at 1.25 Hz; a once-per-second clock is 0.5 mA. | Sensor cadence and background rendering matter. Its memory LCD/MCU are materially different from this OLED/ESP32 board, so its runtime is not a firmware target for the current hardware. [Official specs and current table](https://www.espruino.com/Bangle.js2) |
| PineTime | Hardware provides a separate charge indication pin and a 1 MΩ/1 MΩ battery divider. | Charge state is a hardware signal, separate from battery voltage. This project cannot obtain equivalent certainty by watching voltage recovery; a future board could add charge/power-present telemetry. [PineTime hardware](https://pine64.org/documentation/PineTime/Hardware/) |
| Wear OS | Interactive and low-power ambient states are distinct; ambient updates can be once per minute, with ambient-aware time rendering. | Keep ambient work sparse. The AOD fix applies that principle without removing Smart AOD. [Android ambient guidance](https://developer.android.com/training/wearables/always-on) |
| Apple Watch | Low Power Mode disables Always On and selected background sensing. | Switching AOD Off is a useful immediate test and fallback, even though it is not a diagnosis. Your watch already has a low-battery saver; automatic AOD restriction is not unique to this prototype. [Apple Low Power Mode](https://support.apple.com/en-ie/108320) |

Espressif documents that the C3's main crystal stays powered in BLE light sleep;
the published power-save example gives approximately **2.3 mA** for that mode
versus approximately 140 µA using an external 32 kHz crystal. These are chip/example
conditions, **not total watch current**. The configured XIAO lacks the external
sleep crystal. Do not switch it to an unsupported clock to chase another watch's
numbers. [Espressif BLE clock guidance](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c3/api-guides/low-power-mode/low-power-mode-ble.html),
[official power-save example](https://github.com/espressif/esp-idf/blob/v5.5.5/examples/bluetooth/nimble/power_save/README.md).

## Verification and delivery

- All firmware host suites pass, including the new USB-recovery trace test.
- The real firmware UI simulator passes: 30 background AOD changes cause zero
  extra compositions; minute rollover adds one; normal wake, same-minute AOD
  re-entry and panel refresh still render. Existing alert, game, brightness,
  timer and display-failure checks pass.
- PlatformIO `env:xiao` firmware build passes.
- Android JVM tests/build/lint pass through Gradle's up-to-date checks;
  existing results contain 47 passing tests. They were not forcibly rerun because
  Android source was unchanged. Lint has the limitations described above.
- Mac regression suite and all 9 Python tooling tests pass.
- Installed firmware and source-change patch are stored under
  `diagnostics/power-audit-2026-10-31/`. No commit was created.

USB upload succeeded with the written hash verified. Live boot health passed;
saved brightness (10%), vibration setting, face and step goal were retained.
The render counter remained **19** at uptime 15, 31 and 47 seconds while AOD
residency grew from 1 to 32 seconds. The application USB lock was correctly held
while attached to this computer. Two encrypted/bonded BLE links and the firmware Phone connected event were
observed; the reported phone link reached 120 ms with latency 2. After phone
sync, the render counter also remained at 37 between uptime 20 and 39 seconds.
The owner confirmed the phone showed Connected / Watch ready after installation.
After the owner unplugged and replugged USB, `/dev/cu.usbmodem1401`
enumerated again before opening serial. This verifies basic USB reconnection,
not all full-battery/charger states or battery-only sleep residency/current.

Installation status and exact artifact hash are recorded in that directory's
`verification.json`. Host checks cannot establish battery-life improvement.

## Battery acceptance plan

1. Use a matched baseline/candidate workload: charge, unplug, keep Smart AOD,
   brightness, phone/Mac connections and notification volume the same. Record
   elapsed time to 20% and to shutdown if practical; repeat rather than trusting
   the first percentage drop after unplugging. Do not compare a USB run to a
   battery run. The voltage curve and 5%-tolerance divider need calibration.
2. Repeat with AOD Off. A large improvement isolates display duty/panel power;
   little change shifts attention to CPU/BLE, board leakage and usable cell capacity.
3. Measure average **battery-side** current with USB disconnected: bright,
   stable AOD, panel off, and after 30 minutes untouched/deep asleep. On the
   current faulty INT wire, use the bottom button to wake. Test phone only and
   phone+Mac separately. Any wiring/current-meter work should be performed by
   someone able to avoid shorting the LiPo; no enclosure work was performed here.
4. If an off-screen watch still draws near the inferred 25 mA, inspect sleep
   residency/locks and module/board supply currents before buying a larger cell.
   A 48-hour target needs under 9.4 mA average; 72 hours under 6.25 mA, at the
   nominal 450 mAh capacity. These are budgets, not promised results.
5. Repair and verify INT polarity tracking, interrupt counts and movement wake
   before relying on raise-to-wake after deep sleep. Preserve the fallback until
   an electrical test passes.

The earlier multi-day runtime projection in `POWER.md` was not a measurement and
has been corrected. The immediate software fix is the awake-lock and AOD patch;
the remaining diagnosis requires unplugged measurements and the INT wiring repair.
