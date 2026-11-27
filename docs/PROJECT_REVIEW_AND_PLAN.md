# Project review and improvement plan

**Review date:** 28 October 2026. **Status: awaiting your approval.**

This is an audit and proposal, not authorization to implement the items below.
No application/firmware features, settings, installed apps, or watch firmware were
changed during this review. This document is the audit deliverable.

## 1. Assessment and review scope

The project already covers much of a useful companion watch: notifications,
caller alerts, calendar, weather, steps, Android/Mac media control, timers,
stopwatch, camera remote, phone finding, three offline games, and BLE updates.
The most valuable next step is making those features dependable under disconnects,
overlapping alerts, phone lifecycle changes, and low-power operation.

Reviewed the first-party firmware modules and configuration; Android Kotlin,
manifest/build/UI code; Mac Swift/build/tests; host tests and screen renderer;
CAD and wiring documentation; and Python diagnostic/battery tools. Vendored
`managed_components` and external libraries were considered as dependencies, not
audited line by line. This is a source review, not a penetration test or a new
full discharge, enclosure, or live-call test.

Preserve the event-driven firmware, batched accelerometer reads with gyro off,
changed-row grayscale renderer, phone-side networking, small deterministic game
engines, persistent settings, and host motion replay/screen preview tools.
Those are useful foundations; a wholesale UI or operating-system rewrite is not
needed for this plan.

Validation during this review: firmware protocol/motion/game/stillness host
tests and the Mac regression suite passed. The last Android build's recorded
results contain 15 passing JVM tests; that build was completed before this audit.
Passing helper tests does not establish end-to-end call, BLE, OTA, or battery
reliability.

**Confidence labels:** **C** = behavior/gap established by source; **R** = plausible
failure needing device/trace validation; **O** = previously observed hardware
condition; **F** = optional new behavior. P1 means address before expanding the
feature set; P2 means meaningful correctness/quality work; P3 means polish.

## 2. Hardware boundaries and existing fixes

- XIAO ESP32-C3, configured for an 80 MHz maximum CPU frequency; 4 MB flash.
  The last firmware build occupies about 55% of its application slot. Static RAM
  reporting is not a measurement of free runtime heap or worst-case BLE usage.
- 128 × 96 SSD1327 grayscale OLED and MPU6050 share 400 kHz I²C. A complete
  6,144-byte frame has a theoretical wire time of about 138 ms before overhead.
  Partial changed-row updates are faster; 60 FPS full-screen animation is not a
  reasonable target on this connection.
- Two buttons; no touchscreen, microphone/speaker, heart-rate sensor,
  magnetometer, GNSS receiver, or NFC payment system in the current BOM. The
  vibration motor is disabled/absent. Software can offer phone-backed features
  but cannot supply measurements from missing sensors.
- Ten-minute physical-stillness AOD shutoff, 45-second move-alert dismissal,
  quick-answer call handling, saved-contact lookup, and the three games already
  exist. They are not proposed as new work. The backlog below identifies remaining
  interactions and coverage gaps around them.
- Earlier live diagnostics reported a failed MPU INT wiring test. Firmware falls
  back to polling and button-only deep-sleep wake. That observed hardware problem
  must be verified/repaired before claiming reliable movement wake from deep
  sleep. See H01; it is not proof that the accelerometer itself is defective.

## 3. Comparison with published watches

This compares interaction patterns and capabilities, not prices or an overall
winner. Features vary by watch model, OS, phone, app, and permissions. Published
battery specifications are not a controlled comparison with this prototype.

| Area | This project today | Published reference | Improvement worth adopting here |
|---|---|---|---|
| Notifications | Five-entry history, burst merging, allowlist/DND; entering Alerts marks all read locally. No stable per-notification identity/actions. | Apple documents retained unread notifications, individual dismissal and clear-all. [Apple notifications](https://support.apple.com/en-gb/guide/watch/apde978ebff5/watchos) | IDs, per-item read/dismiss, configurable history, privacy previews and delivery state. Distinguish watch-read, phone-dismissed and message-read. |
| Notification policy | Mostly global popup/flash behavior. | Garmin documents per-app settings, preview privacy and notification timeouts on supported watches. [Garmin manual](https://www8.garmin.com/manuals/webhelp/GUID-EA668398-46E4-42E4-8163-12F6CB299F0E/EN-GB/GUID-043F879B-FC35-4B22-A025-DF91C157B13F.html) | App-specific quiet alerts, shorter summaries and adjustable timeouts without losing history. |
| Calls | Ringing display, contact lookup when identifiable, decline action, end-state bridge. No audio hardware. | Apple supports answering through its microphone/speaker or other audio devices as well as declining. [Apple calls](https://support.apple.com/en-euro/guide/watch/apd32b6c5658/watchos) | First make call sessions/end states dependable. Any future Answer-on-phone control is app-dependent; talking into this watch requires new hardware. |
| Media | Android and Mac metadata; automatic source arbitration; play/pause and next from the watch. | Apple exposes a device selector plus backward/forward and volume. [Apple Now Playing](https://support.apple.com/guide/watch/now-playing-apd4ea5db227/watchos) | Auto/Phone/Mac selection, visible selected source, previous/volume where the peer supports them, and confirmed action results. |
| Time tools | One preset countdown, stopwatch; no standalone recurring alarm UI. | Apple offers custom/recent/repeating and multiple timers. [Apple timers](https://support.apple.com/guide/watch/timers-apdf448955b2/watchos) InfiniTime documents alarms, stopwatch and timer. [InfiniTime features](https://docs.infinitime.io/en/latest/what-is-infinitime/index.html) | A persistent custom timer, repeat-last, laps and scheduled alarms before considering multiple simultaneous timers. |
| Movement reminders | Daytime reminder after 50 minutes without a qualifying step block; 45-second popup. | Garmin describes an inactivity reminder and movement-based reset, with options varying by model. [Garmin move alerts](https://support.garmin.com/da-DK/?faq=D5U2XIryT42DNzEmqvPVk8&tab=topics) | Configurable interval/hours, snooze and better worn-versus-table handling. Preserve your chosen 45-second dismissal. |
| Wake/privacy | Learned viewing pose and physical-stillness AOD; stillness is a wear heuristic. | Apple documents wrist/orientation configuration and automatic locking using Wrist Detection. [Apple wake/lock](https://support.apple.com/guide/watch/wake-and-unlock-apd0e1e73b6f/watchos) | Expose wrist/orientation and privacy controls. Do not treat accelerometer stillness as secure proof that the watch is off-wrist. |
| Open-watch experience | Three native games, four faces, custom Android/Mac companions; monolithic watch page routing. | Bangle.js offers a browser app loader and a memory LCD. InfiniTime has separate apps, companion integrations and BLE updates. [Bangle.js 2](https://www.espruino.com/Bangle.js2), [InfiniTime](https://github.com/InfiniTimeOrg/InfiniTime) | A small page/app registry, favorites, shared lifecycle and capability/version protocol. A general app store is a much larger optional project. |
| Fitness and outdoor sensors | Steps; fixed-coefficient distance/calorie estimates; phone-forwarded navigation. | Bangle.js 2 includes GPS, heart-rate and other sensors absent here. [Hardware list](https://www.espruino.com/Bangle.js2) | Calibrated steps, honest estimates and optional phone-assisted walk recording. Independent GPS/heart-rate require a hardware revision. |

Power deserves a hardware-aware comparison. Bangle.js publishes low idle currents
for its Nordic/memory-LCD design; Espressif documents materially different BLE
power behavior depending on the ESP32-C3 clock source. This is a reason to measure
and potentially revise hardware, not a promise that firmware tuning will reproduce
another watch's advertised runtime. [Bangle power](https://www.espruino.com/Bangle.js2),
[Espressif BLE low-power guide](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c3/api-guides/low-power-mode/low-power-mode-ble.html)

## 4. Prioritized code and reliability backlog

Evidence is relative to the repository. `FW` = `firmware/smartwatch/`, `APP` =
`android/SmartWatchCompanion/app/src/main/java/com/smartwatch/companion/`, and
`MAC` = `mac/SmartWatchMac/`. Line numbers refer to this review snapshot.

| ID / priority | Finding and evidence | Proposed result and acceptance check |
|---|---|---|
| **R01 · P1 · C** | Control RX uses ordinary WRITE, while peers assign their own phone/Mac roles. Bench `SIM`, step reset and config commands are shipping. `FW/ble_notify.cpp:256,263,398,695`. | Authorized owner pairing, encrypted control writes, separate peer capabilities, development-only bench commands. An unfamiliar client cannot change settings/steps or claim the phone role; authorized Android/Mac/HID still work. |
| **R02 · P1 · C** | Both ends can silently lose critical state: firmware ignores full RX queue; Android uses DROP_OLDEST and inaccurate queue accounting. `FW/ble_notify.cpp:156`; `APP/WatchBleManager.kt:124,752`. | Prioritized/coalesced state plus application receipts for critical commands. Queue saturation during calls/games/OTA cannot permanently lose CALL end, settings or resets; counters return to zero. |
| **R03 · P1 · C** | Android truncates whole structured payloads after formatting. Long MEDIA can lose `playing`; NAV/EVT limits count characters, not bytes. `APP/WatchProtocol.kt:81,87,95`; `WatchBleManager.kt:785`. | Shared field-aware byte budgets, required-field reservation and negotiated write limits. Round-trip ASCII, Indic text and emoji at small/default/large MTUs without losing flags or numbers. |
| **R04 · P1 · C** | Android can report ready after a failed/missing notification subscription. Several GATT callbacks lack current-client/operation checks. `APP/WatchBleManager.kt:580–633`. | Separate connected/subscribed/identified/ready states, connection generations, scoped ACKs and bounded retries. Old callbacks cannot complete a new operation; failed CCCD never shows full readiness. |
| **R05 · P1/P2 · C+R** | Latest call handling correlates ongoing calls by package, not session; any ongoing call from the same app wins reconciliation. `APP/CallAlertPolicy.kt:5`; `NotificationService.kt:418,437`. | Call-session/key-replacement model, per-subscription correlation where available, and a conservative ambiguous-state policy. Replay quick answers, call waiting, dual SIM, WhatsApp and simultaneous incoming/ongoing notifications. Existing quick-answer fix remains in place. |
| **R06 · P2 · C** | Listener/watch reconnect does not reconcile an already ringing call; phone-state registration lacks a current-state snapshot. `APP/NotificationService.kt:110,158`; `BleForegroundService.kt:233`. | Reconcile current notifications and supported telephony state on connection/permission changes. Restarting the app or reconnecting mid-ring displays the correct current state without reviving an ended call. |
| **R07 · P2 · C** | Delayed burst notifications survive source removal and do not recheck DND at delivery; disconnected held items lack source-key cancellation. `APP/NotificationService.kt:309–329`; `WatchBleManager.kt:714–726`. | Key/revision-aware notifications, cancellation and delivery-time policy checks. Dismissed or newly blocked/DND-suppressed items do not appear later after settle/reconnect. |
| **R08 · P2 · C** | Calls, timers, navigation and notifications share one flash pattern. Ending one can cancel another. Move alert can overwrite timer completion, and its countdown redraws every loop. `FW/display.cpp:354`; `screen.cpp:1225,1576`; `timers.cpp:121`. | Alert ownership/priority and bounded pending queue; dirty only when the countdown second changes. Test every overlap/dismissal order, keeping move dismissal at 45 s and call flashes stopped after answer. |
| **R09 · P1 · C** | OTA global state is not bound to a peer/session, and BLE host/loop mutate it without synchronization. `FW/ble_notify.cpp:136`; `ota.cpp:43,49,124`. | One updater owner/task and authorized transfer ID; clean disconnect/cancel semantics. A second peer cannot replace/abort the transfer; timeout/chunk/end races are deterministic. |
| **R10 · P1/P2 · C+R** | Transfer/image verification is not verified deployment. Android says Done before reboot/version confirmation. Rollback is enabled, but Arduino's default early validation precedes sketch health checks. `APP/WatchBleManager.kt:943`; `FW/ota.cpp:98`; `firmware/sdkconfig.xiao:631`. | Version/capability handshake, transferred/verified/rebooted states and application-owned deferred health validation. Test failed startup/rollback and verify the running version. Evaluate software release signatures; any irreversible secure-boot/eFuse work needs separate approval. |
| **R11 · P2 · C** | OTA picker reads an unbounded document synchronously before size validation. `APP/WatchCards.kt:207–214`. | Bounded IO off the UI thread, cancellation and clear errors. Huge files and slow/broken providers cannot freeze/exhaust the app; valid firmware still uploads. |
| **R12 · P1/P2 · C+R** | Charging trend latches until a sufficiently negative voltage delta; slow discharge may retain Charging and inhibit saver/deep sleep. `FW/battery.cpp:85–96`; `power.cpp:159`. | Expiring confidence and charging/full/discharging/unknown states; use a charger signal only if available. Replay full/plateau/unplug/load-recovery traces and confirm against measurements. Do not claim voltage alone perfectly proves charging. |
| **R13 · P2 · C** | AOD uses physical stillness now, but notification wakes still reset the separate worn timer used for deep sleep and move reminders. `FW/display.cpp:295`; `motion.cpp:620–630`; `timers.cpp:114`. | Distinct physical movement, user interaction and notification clocks throughout power policy. An untouched watch receiving notifications reaches the intended off-wrist sleep boundary; ten-minute AOD behavior is preserved. |
| **R14 · P2 · C** | A paused timer prevents deep sleep indefinitely. `FW/timers.cpp:90`; `power.cpp:160`. | Persist paused remaining time and allow appropriate sleep; specify running-timer deadline/wake behavior separately. Overnight pause/reboot/resume must preserve remaining time without excessive drain. |
| **R15 · P2 · C** | Missing/failing motion sensor lacks bounded recovery; display recovery is stronger. Graphics continues chunks after an I²C data failure. `FW/motion.cpp:175,477`; `gfx.cpp:150`. | Re-probe/reinitialize with backoff, sample freshness and visible degraded mode; stop frame transfer on first error. Sensor/display disconnect/reconnect cannot indefinitely stall controls or feed stale tilt. |
| **R16 · P2 · C** | Freshness uses mutable local-epoch time; backward changes can make old weather appear fresh. `FW/phone_data.cpp:64`; `clock.cpp:96`. | UTC timestamps plus timezone for presentation, monotonic age where appropriate, retained-age rules across sleep. Test DST, timezone/manual clock changes, midnight and stale cache reconnect. |
| **R17 · P2 · C** | Steps are assigned the phone's receipt date, with no dated offline backfill. Missing days become zero; zero days are excluded from the displayed 7-day average. `APP/BleForegroundService.kt:208`; `SettingsManager.kt:165`; `WatchCards.kt:49–53`. | Small dated daily journal on watch, acknowledged backfill, explicit missing/zero/reset semantics and correctly named averages. Validate offline days, midnight, timezone travel and resets. |
| **R18 · P2 · C** | Battery chart appends a current point from an old stored percentage even when disconnected. `APP/WatchCards.kt:77–79`. | Timestamped readings, gaps and last-seen age. A 12-hour disconnect must not look like a measured flat battery trace. |
| **R19 · P2 · C** | Android may pick a paused player before a playing one, and closing all players does not clear metadata. `APP/NotificationService.kt:217–238`. | Playing-first selection, explicit clearing and source stability. Paused Music + playing Spotify works in either controller order; displayed and controlled source agree. |
| **R20 · P1/P2 · C** | Mac reports handshake success before HELLO succeeds; failed writes are logged/dropped with no write watchdog. `MAC/WatchBLEManager.swift:261–274,434`. | Ready only after identification/capability acknowledgement; bounded writes/retries and meaningful status. Rejected/missing HELLO callbacks cannot leave a false green connection. |
| **R21 · P2 · C+R** | Mac refreshes queue without coalescing; slow queries can continually invalidate older results and delay controls. Private MediaRemote callback/ABI availability is not guaranteed. `MAC/MediaMonitor.swift:139–175`; `MediaRemote.swift:21–44`. | One refresh in flight, latest pending refresh, bounded provider timeout, prioritized control work and independently usable fallback providers. Inject slow/no callbacks and denied Automation permission. |
| **R22 · P2/P3 · C** | UI status does not reflect feature capabilities: motor controls with no motor, optimistic reset success, incomplete AOD help, initial permission batch, silently capped app list. `APP/MainActivity.kt:164,1183,1641,1835`. | Feature-specific permission/help/status, supported-capability UI, pending/confirmed/error actions and accessible full app list. Test denied permissions, large text/TalkBack, motor absent and disconnected commands. |
| **R23 · P2 · C** | Camera initialization completion is treated as success without checking the future result. `APP/CameraActivity.kt:116–124`. | Report Ready only after successful initialization/binding; distinct unavailable/permission/busy states and recovery. Fault injection cannot yield false Ready or permanent Busy. |
| **R24 · P2 · C** | Notification and media content are logged; last notification is persisted; backup/retention controls are absent. `APP/NotificationService.kt:322`; `SettingsManager.kt:146`; `AndroidManifest.xml:41`; `MAC/WatchBLEManager.swift:125`. | Redacted routine logs, opt-in diagnostic capture, clear/retention controls and explicit backup exclusions for sensitive content. Exported diagnostics contain status/timing, not message bodies by default. |
| **R25 · P1/P2 · C** | CAD intersection exceptions return zero overlap, and files are exported before reporting failed fit. `case/watch_case.py:348–353,434–477`. | Fail closed on geometry errors, validate first, stage/export atomically with revision/BOM manifest. Broken geometry/collisions cannot overwrite the last validated printable revision. |
| **R26 · P2 · C** | Case instructions reverse top/bottom wiring relative to firmware/WIRING. `case/README.md:81–82`; `docs/WIRING.md:24`. | One hardware pin/BOM definition, synchronized assembly instructions and consistency check. Trace top D10 and bottom/wake D0 on the actual build. |
| **R27 · P2 · C** | Battery analyzer embeds an older voltage curve; runner unconditionally calls Windows-only ctypes on Mac; tooling has personal paths/local ingestion defaults. `tools/battery_test/analyze.py:14`; `battery_test.py:148`; `tools/capture_debug_serial.py:9`; `case/render_previews.py:26`. | Shared/exported calibration, portable optional keep-awake/dependency discovery, configurable paths and opt-in ingestion. Golden voltage fixtures agree with firmware; help/preflight work on supported hosts. |
| **R28 · P2 · C** | Machine-specific build path, floating library ranges, static app versions, no source-to-artifact manifest or root project license/CI. Many additions are still untracked. `firmware/platformio.ini:17,25`; Android `app/build.gradle:14`; `MAC/Info.plist:17`; current Git inventory. | Reviewed source baseline preserving existing work; portable locked build, explicit first-party license, CI and version/checksum manifest for firmware/APK/Mac. A fresh machine can reproduce a named release. No automatic commits of existing changes. |
| **R29 · P1 validation gap** | Tests cover helpers well but omit actual GATT generations, service lifecycle, call notifications, OTA races, charging inference and alert arbitration. `firmware/test/Makefile`; Android `app/src/test`; `mac/test/Tests.swift`. | Injectable clock/BLE/media/power adapters, replay fixtures and targeted device acceptance tests. Each reliability fix ships with a regression reproducing its failure path. |
| **R30 · P2/P3 · C** | Step checkpoints persist the whole preferences group; result checking and migration are limited; day tags omit the year. `FW/smartwatch.ino:81–105,135`; `motion.cpp:280`. | Separate settings/checkpoint writes, check failures, schema migration and full dates. Measure write cost rather than assume every unchanged NVS key is rewritten; state a bounded loss budget for sudden power-off. |

## 5. Optional features that fit the current hardware

These are choices, not approved implementation. Reliability work above should
land first. **S/M/L** are relative engineering effort, not delivery dates.

| ID | Feature | User-visible behavior | Effort / dependency |
|---|---|---|---|
| **F01** | Favorites/page order and launcher | Keep Clock/Alerts/Music nearby; move games/tools into a small launcher; hide unused pages. | M; shared page lifecycle. |
| **F02** | Quick settings on watch | DND/quiet mode, brightness, AOD, battery saver and connection status without opening the phone. | M; confirmed settings sync/capabilities. |
| **F03** | Notification privacy and controls | Summary-first preview, per-app popup/flash policy, individual clear and bounded history. | M; R02/R07/R08. |
| **F04** | Explicit media source and richer controls | Auto/Phone/Mac selector; previous/volume only when advertised as supported. Show last sync/source rather than silently switching. | M; R03/R04/R19–R21. |
| **F05** | Persistent recurring alarms | Phone-configured schedules, on-watch enable/snooze; work offline after sync. Define missed-alarm/reboot/timezone behavior. | L; reliable time, retained deadlines, effective alert hardware. Flash-only alarms cannot promise to wake a sleeping user. |
| **F06** | Better timer/stopwatch | Custom durations, repeat-last, favorite presets and stopwatch laps; consider multiple timers only after persistence/priority works. | M/L; R08/R14/R16. |
| **F07** | Configurable move reminders and quiet hours | Interval/daytime settings, snooze and temporary mute; retain 45-second auto-dismiss. Separate bedtime, notifications and timer exceptions. | M; R08/R13. |
| **F08** | Useful weather/agenda details | Last-updated/offline badges, compact hourly/rain outlook if the provider supports it, selected calendars, all-day/ongoing distinctions. | M; R03/R16 and provider/permission tests. |
| **F09** | Better activity summaries | Stride calibration, estimated distance clearly labeled, goals/streaks and a walk-session duration/steps summary. | M; R17; validate against counted walks. Calories remain coarse estimates without additional sensing/validation. |
| **F10** | Optional notification dismissal sync | Clearing an eligible watch item can dismiss that phone notification, using its stable ID. It does not promise to mark a message read. | M; R01/R02/R07; opt-in. |
| **F11** | Optional canned replies | Choose a few phrases with buttons only when the originating Android notification exposes a usable reply action; show unsupported/sent/error status. | L; stable IDs, capability protocol and user-selected content. Never send automatically. |
| **F12** | Game controls/resume | Watch-configurable tilt orientation and sensitivity, game speed, optional held-button paddle control, resume card after sleep, optional two-turn Snake buffer. | M; input/lifecycle regression tests; measure frame and input latency. |
| **F13** | Diagnostics and backup/export | One health screen for sensor/INT, BLE stages, last sync, permission and firmware versions; opt-in redacted logs and CSV activity/battery export. | M; R24/R27/R28. |
| **F14** | Clock personalization | 12/24-hour choice, manual time fallback, wrist/button orientation, selectable compact face fields. | M; R16 and font/layout previews. |
| **F15** | Phone-assisted walk recording | Optional phone GPS route/distance for a started session, explicitly labeled phone-assisted. | L; permission/background/battery design and stable session sync. No standalone GPS claim. |
| **F16** | Optional phone-left-behind alert | Debounced separation notice with quiet times and explicit disable option. | M; reliable connection model first; test false positives from radio loss and watch sleep. |

Android supports replies only through actions provided by the source app, and
notification cancellation is a separate operation from reading a message.
[RemoteInput](https://developer.android.com/reference/android/app/RemoteInput),
[NotificationListenerService](https://developer.android.com/reference/android/service/notification/NotificationListenerService)

## 6. Hardware work — separate approval and budget

| ID | Proposal | Why / validation |
|---|---|---|
| **H01 · first** | Verify and repair MPU INT → D3/GPIO5 wiring; surface fault status. | Previously observed failed electrical toggle test. Verify rising/falling behavior, interrupt count and light/deep-sleep movement wake. Polling remains the fallback until proven. |
| **H02** | Restore a small haptic motor with a validated driver/BOM/case variant. | Notifications and alarms are easy to miss with flash-only feedback. Check real fit, drive current, brownouts and on-wrist feel before choosing a motor. |
| **H03** | Evaluate lower-power motion sensor and charger/fuel-gauge telemetry. | Offload step counting and obtain better power/charge evidence. Bosch documents hardware step counting on BMA400; it is an evaluation candidate, not a drop-in promise. [Bosch BMA400](https://www.bosch-sensortec.com/en/products/motion-sensors/accelerometers/bma400) |
| **H04** | Refine case, wiring strain relief, antenna clearance and sweat protection. | Explicit motor/no-motor variants, revisioned outputs, measured button travel/comfort; verify radio range with the assembled case. No water-resistance rating without physical validation. |
| **H05** | Evaluate a future MCU/display architecture only after power measurements. | A BLE-focused MCU plus memory LCD could improve always-on runtime; SPI could improve animation bandwidth. This is a new-board project with driver, charging, enclosure and migration cost, not an in-place firmware setting. |

Defer heart-rate/SpO₂/ECG, clinical sleep stages, dependable fall/SOS detection,
standalone GPS, NFC payments and wrist-call audio. The current hardware and
validation do not support those promises. Basic rest/inactivity visualization
could be explored later, clearly labeled as an estimate.

## 7. Proposed delivery plan and approval gates

The packages below are ordered by dependency. Each produces a small reviewable
change set, test evidence and a compatibility/recovery note. Existing thresholds
(45-second move alerts and ten-minute AOD cutoff) remain acceptance requirements.

| Stage | Scope / output | Exit gate |
|---|---|---|
| **0. Baseline and validation setup** | Preserve/review current source, versions and known device behavior; R25–R29 foundations, including safe CAD validation; a hardware checklist for H01. Record a phone+Mac+watch compatibility matrix and battery baseline. | Named baseline artifacts and repeatable tests; no claims of measured runtime without a discharge/current test. Hardware inspection/repair is separately authorized. |
| **1A. Reliable, authorized transport** | R01–R04, R19–R21 and associated R29 fixtures. Field-safe messages, connection generations, honest ready state, critical-state delivery, owner authorization, bounded Mac providers and version/capability negotiation. | Saturation, delayed ACKs, low MTU, Unicode, stale callbacks, slow media providers, reconnect and unfamiliar-peer tests pass on phone/Mac/HID combinations. |
| **1B. Calls and alert lifecycle** | R05–R08 plus state resync from R06. Call/notification identity, removal/DND cancellation, alert priorities and efficient countdown rendering. | Under-five-second answer/reject/miss, key churn, call waiting/dual SIM where supported, and overlapping call/timer/navigation/game tests. No stuck flash or resurrected ended call. |
| **1C. Safer updates** | R09–R11; explicit update ownership, synchronized state, bounded file loading, deferred health check and running-version confirmation. | Bad/oversized images, competing peers, permission changes, cancellation, disconnect, stall/end races and failed-start recovery. Plan recovery before power-interruption tests. |
| **1D. Power and recovery** | R12–R15, calibration/tool work from R27 and H01 verification. Correct charge inference, independent inactivity clocks, paused timer persistence and sensor/bus recovery. | Ten-minute AOD and 45-second reminder boundaries; untouched watch with periodic notifications; charge/full/unplug traces; missing/recovered sensors; paused overnight timer. Full battery runs are a separate elapsed-time gate. |
| **2. Trustworthy data and product polish** | R16–R18, R22–R24/R30; histories/freshness, honest camera/settings/status and privacy controls. Refactor only along tested lifecycle boundaries. | Offline multi-day steps, zero/missing days, time travel/DST, stale weather/battery, denied permissions and camera failure tests. Large text/TalkBack and watch previews remain readable. |
| **3. Selected feature batch** | Implement only the F-items you choose. Recommended first batch: **F01, F02, F04, F06, F07, F12**; alarms F05 after alert/time reliability and an explicit decision about haptics. | Demonstrate each interaction in previews and on the watch; preserve baseline radio/power behavior and measure any regression. Replies/dismissal require their own opt-in/device tests. |
| **4. Optional hardware revision** | Only approved H-items; evaluate BOM, power, pin budget, case and migration plan before ordering/printing. | Electrical/fit/radio/power acceptance on an assembled prototype. No untested battery-life, waterproofing or health claims. |

**Planning effort:** transport, call lifecycle, OTA and power are each multi-change
packages, not one-line fixes. Treat each as a medium-to-large work item; optional
feature rows have relative sizes above. Calendar estimates should be set after
Stage 0 confirms the test seams, hardware state and exact chosen scope, rather
than inventing a fixed completion date now.

**Required regression matrix after approval:**

1. Phone only; Mac only; phone + Mac; HID without the Mac app.
2. Reconnect after Bluetooth toggles, phone process death, Mac sleep/relaunch,
   watch deep sleep and permission changes.
3. Real chosen-dialer and WhatsApp call sequences, including rapid answer and
   contact data present/absent. Multiple-call behavior documented if APIs limit it.
4. Queue bursts, malformed/long Unicode messages, I²C/sensor failures and OTA
   interruptions with a recovery path.
5. AOD/move/paused-timer boundaries with clock changes and overlapping alerts.
6. Charge/unplug and representative worn/rest/game power profiles; compare the
   same usage workload, not another watch's marketing battery claim.

**Approval requested:** choose stages and optional feature IDs. My recommendation
is to approve **Stage 0 and Stages 1A–1D first**, review their results, then choose
the Stage 2/3 feature batch. Hardware purchases, MCU/display migration and
irreversible security provisioning are not included in that approval.

All feature additions and code fixes in this document remain proposals until you
approve the scope. No implementation will start from this audit alone.
