# Agenda and brightness update — 1.2.0

Installed on the connected watch and CPH2487 phone after the user connected the
devices and requested the app-install retry. The initial build-only request was
completed before deployment.

## Agenda

The phone queries the whole of today and tomorrow, including finished events.
The app's **On Your Watch → Choose calendars** controls which visible calendars
are included. An explicit empty selection means no calendars. Repeated rows and
shared-UID copies of the same occurrence are removed; matching titles alone are
never used to merge events. Declined, cancelled, and deleted entries are excluded.
All-day events use calendar dates; timed events retain UTC ordering and their
individual local offsets, including daylight-saving changes.

The watch holds a 32-event window for each day, plus separate staging buffers.
Counts describe the entire day. Additional windows are fetched while browsing,
so the 32-item cache is not a full-day limit. Incomplete or superseded transfers
cannot replace the last complete window. Calendar messages yield to calls and
controls between each acknowledged packet. Selecting an event tells the phone
its occurrence identity; inserts and refreshes preserve that selection.

| Input on Agenda | Action |
|---|---|
| Hold top on summary | Browse the full day |
| Tap top / bottom while browsing | Next / previous event |
| Hold top while browsing | Today / tomorrow |
| Hold bottom while browsing | Return to summary |
| Double top | Home |

The summary shows total and all-day counts and upcoming timed events from its
window. Browsing shows the date, time, title, location, position and cache age.
Permission errors, query failures and offline caches have explicit states. Cached
events remain available offline; fetching outside a cached window needs the phone.
The cache is in RAM and is repopulated after a watch restart.

Refreshes run on provider changes (two-second debounce), reconnect, calendar
selection, manual Refresh, time/date/timezone changes, and every five minutes
while connected. Page entry and browsing can request a window from the phone's
current full-day cache. The watch retries a missing window after 15 seconds;
the normal periodic refresh also recovers failed transfers.

## Brightness

The carousel is Clock → Alerts → Agenda → Weather → Steps → Music → Timer →
Stopwatch → Camera → Find phone → Games → **Brightness** → Clock.
**Tap bottom from Clock to reach Brightness.** As elsewhere, the first press
while asleep wakes the display.

Hold top to raise base brightness by five percentage points; hold bottom to
lower it by five. After the normal 700 ms long press, keeping that button held
repeats the step every 250 ms, bounded to 0–100. Release, a two-button chord,
leaving the page, an alert or sleep stops repetition; a new press must complete
its own long-press threshold. Short taps still navigate normally. The final value
is saved and synced when the hold stops, avoiding repeated NVS writes. At 0 the existing
OLED current curve still supplies a readable minimum. The watch saves changes
and reports them to the phone. On reconnect, pending watch edits are reconciled
before the phone can overwrite them; an old CONFIG cannot change managed brightness.

The phone's **Display & Vibration → Time-based brightness** switch enables this
local-time schedule (on by default):

| Time | Relative to saved base |
|---|---|
| 07:00–11:00 | Base |
| 11:00–15:00 | +15%, capped at 100 |
| 15:00–19:00 | Base |
| 19:00–07:00 | −20% |

Transitions blend over ten minutes after each boundary. A base of 60 becomes
69 at noon and 48 after the evening transition. The schedule never rewrites or
compounds the saved base. Invalid time uses base brightness. DND and saver caps
retain priority; schedule and settings changes do not wake or brighten AOD.
These are contrast settings, not measured luminance; no light sensor is fitted.

## Compatibility and verification

Both the APK and firmware are needed for full-day browsing and watch brightness
sync. Protocol 2 remains compatible with the Mac companion. The Android app uses
capability flags and labels older firmware's three-event fallback honestly.

Automated coverage includes 0/1/3/12/32/40/100-event days, occurrence deduplication,
overnight/all-day/DST cases, selection after inserts, UTF-8 packet fitting,
interleaved and interrupted snapshots, stale revisions, window paging and the
actual button/render paths. Brightness checks cover schedule boundaries, invalid
time, limits, stale phone settings and asleep/AOD behavior. Existing firmware,
game progression, call-overlay and OLED recovery regression checks also run.

Watch layouts are rendered from the real UI code and SSD1327 byte stream:
[agenda and brightness preview](../firmware/preview/screens/agenda_brightness.png).
Build artifacts and SHA-256 provenance are prepared under
`diagnostics/releases/1.2.0/`.

Final build verification: Android 1.2.0 (code 3) assembled successfully; all 43
JVM tests passed. The XIAO firmware compiled successfully (58,688 bytes static
RAM, about 18%; about 57% of the application flash slot). Firmware host tests and
the complete watch preview/button regression harness passed. Screen renders
were inspected for clipped labels and controls. The release manifest records the
source and the exact packaged APK/firmware hashes.

## Device verification — 29 October 2026

- XIAO USB flash completed and its data hash verified. The flashed binary matches
  the packaged firmware. OLED and MPU initialization completed, and deferred boot
  health passed without crash markers in the captured diagnostics.
- Live serial button shortcuts verified bottom from Clock → Brightness, both
  brightness holds, wrapping back to Clock, and Agenda browse/day/back controls.
- Android's streamed installer stalled. The requested retry used a full file
  push followed by installation and succeeded. Installed version is 1.2.0/code 3;
  its APK SHA-256 matches the packaged APK. Calendar, contacts and phone-state
  permissions remained granted.
- A phone Bluetooth restart restored the post-flash connection. The companion
  identified Prabhav's Smartwatch and received the new brightness-state packets.
  No calendar query or Android runtime errors appeared in the inspected logs.
  At that check, the saved base was 30 and the time-based schedule was enabled.
- Local evidence: `diagnostics/agenda-brightness-device.jsonl`,
  `diagnostics/agenda-brightness-button-check.log`,
  `diagnostics/agenda-brightness-reconnect.jsonl`, and
  `diagnostics/releases/1.2.0/device-verification.json`.

Still to verify with the user: comparison against their actual Calendar day and
chosen subscriptions, and OLED appearance. Complete offline
reconciliation and larger-day paging have automated coverage; they have not been
recreated end to end with the user's live calendar after installation.

## Continuous-hold follow-up

The firmware-only follow-up is flashed and verified. It repeats a five-point
brightness step every 250 ms after the initial long press. The saved press token
prevents a quick release/repress from continuing an earlier hold; both-button
input, overlays, page changes and sleep cancel it. Final-value persistence and
phone sync happen when the hold ends. The existing Android 1.2.0 app is compatible.

Firmware host tests and the real UI/button preview harness passed, covering
repeat timing, delayed frames, release/repress, limits, chords, alerts, sleep and
millis rollover. The build uses 58,712 bytes of static RAM and 750,009 bytes of
application flash. USB flashing verified the data hash, deferred boot health
passed, and the phone reconnected and received brightness-state messages.

The user then physically held and released a button and confirmed: "Yes, it works."
The binary, boot capture, verification record and source/artifact manifest are
in `diagnostics/releases/1.2.0/brightness-hold/`.
