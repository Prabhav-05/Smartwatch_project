# Reliability and OLED update — 1.1.0 / protocol 2

Approved scope: Stage 0 and Stages 1A–1D from
[the project review](PROJECT_REVIEW_AND_PLAN.md), plus OLED brightness improvements.
Optional feature batches and hardware changes remain separate decisions.

## Changes

- Phone, Mac and watch negotiate protocol 2 before declaring the link ready.
  Critical phone state uses acknowledged, deduplicated messages; bounded queues
  prioritize controls and replace obsolete state. UTF-8 field fitting preserves
  required trailing fields instead of truncating whole packets.
- Watch commands require an encrypted, bonded owner. Hold both watch buttons to
  open a two-minute enrollment window when adding or replacing an owner. Existing
  bonds can migrate into an unclaimed role; a watch with no saved owners opens an
  initial enrollment window. Bench simulation commands are disabled by default.
- Calls use active-session reconciliation and fresh contact lookup. Notification
  removal, replacement, DND and reconnect are checked before delivery. Alert
  priority is call, timer, movement reminder, then notification; ending one alert
  cannot cancel another alert's pulse. Movement alerts dismiss at 45 seconds.
- OTA transfers belong to one owner connection and synchronize transfer state.
  File loading is bounded and runs off the Android main thread. Completion waits
  for the target build ID and boot-health confirmation after reconnect. Pending
  images require ten continuous healthy seconds; a failed health check reaches a
  rollback deadline after 60 seconds. USB recovery remains available.
- Voltage-based charging evidence expires instead of permanently treating a full
  battery as charging. Physical stillness is independent of notification wakes.
  Both AOD modes switch off at ten minutes of physical stillness. Paused countdowns
  allow deep sleep and restore paused after a deliberate restart/deep sleep.
- Missing motion sensors are retried; failed OLED transfers stop immediately and
  recovered panels receive full initialization. Mac media providers have bounded
  waits and stale callbacks cannot advance a newer connection.
- CAD validates geometry before staging/publishing exports. Portable diagnostic
  tools share the firmware battery curve. Dependency versions are pinned and
  release manifests record source/artifact hashes without committing existing work.

## OLED brightness

The slider uses a quadratic current curve for finer control at the low end.
Zero is minimum readable brightness; 100 retains maximum daytime contrast.
Brightness changes and dim/wake transitions ramp over 180 ms. Dim uses about
one fifth of active contrast and AOD remains capped at register value 3.
Changing the slider while asleep does not wake or brighten AOD.

The configured DND time window caps active and alert brightness; battery saver
also caps active brightness. Alerts use a thin border pulse without full-screen
white inversion. Boot/recovery configures contrast while the panel is off.

These are SSD1327 current-register values, not calibrated nits. No ambient-light
sensor is fitted, so this update cannot automatically measure room brightness.
The current-control behavior is described in the
[SSD1327 datasheet](https://cdn-learn.adafruit.com/assets/assets/000/111/025/original/SSD1327_v1.8.pdf).

## Verification and remaining device checks

The subsequent naming update enables scan responses before setting the complete
`Prabhav's Smartwatch` name, keeping it separate from the full UUID packet. Android
connection labels and the Mac menu use the same name after watch identification,
without falling back to a transport address. Android's Bluetooth service now
reports that name, and the user confirmed the Bluetooth name is displaying
correctly. Naming firmware build: `fa3cbc78`; its artifact manifest is
`diagnostics/releases/1.1.0/naming-manifest.json`.

Local deployment verified on 2026-10-29:

- Final firmware build `b91b491f` flashed over USB with the written hash verified.
  Boot found the OLED and MPU6050, established encrypted/bonded links, synced the
  phone clock and passed the deferred boot-health check.
- Android 1.1.0 (code 2) installed on CPH2487. The installed APK SHA-256 matches
  the tested build: `fc7787d83aac77ecd62ae57eb29a5632c479e11510e7ef6af9adffb058bf0177`.
  All 35 JVM tests passed. A clean app restart reached Watch ready in about
  2.3 seconds, exchanged state and returned to Bluetooth low-power mode.
- Device testing exposed queued scan callbacks replacing connection attempts.
  The final app claims one result per scan generation, excludes scans during
  connection setup, and preserves Android's bonded-device service cache.
- The matching signed Mac 1.1.0 binary is running. Firmware host/UI checks,
  Mac regression checks and all 9 tooling checks passed. CI configuration is
  added; the hosted CI workflow has not been run in this session.

The local source/artifact manifest is saved under
`diagnostics/releases/1.1.0/manifest.json`. This preserves the existing dirty
working tree; no commit was created.

Host checks exercise protocol parsing/field limits, owner routing and generation
reuse, OTA transfer races/errors and boot-health deadlines, charge evidence,
motion/physical inactivity, game rules, and actual watch UI alert/display timing.
The UI simulation includes elapsed I2C-command time and failed display writes.
Android JVM tests, Mac media/transport tests and portable tool/CAD tests accompany
the changes. Commands are documented in [tools/README.md](../tools/README.md).

Physical acceptance still requires the actual dialer's quick answer/reject,
call waiting/dual SIM behavior, unplug/charge traces, sensor removal/recovery and
a full battery workload. Software simulations do not establish battery runtime.
The known MPU INT wiring fault requires physical inspection; polling continues
to support motion sensing, but motion wake from deep sleep needs the INT wire.

Use the matched phone/Mac/firmware update together. Protocol 1 companions do not
provide protocol 2 readiness and acknowledgments. The release manifest identifies
the local build artifacts; it is not proof of installation or a public release.
The owner has not selected a first-party public license. Existing work remains
uncommitted and vendored dependency licenses retain their own terms.
