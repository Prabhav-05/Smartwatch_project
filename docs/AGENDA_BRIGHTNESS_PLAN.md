# Agenda and brightness proposal

Status: approved and implemented for the 1.2.0 build. User amendment: Brightness
is the **last page**, so bottom from Clock opens it directly. Built and validated
first, then installed after the user connected the devices and requested retrying
the phone installation.

The findings below describe the code before this update. Implementation,
controls, protocol details and verification are recorded in
[AGENDA_BRIGHTNESS_UPDATE.md](AGENDA_BRIGHTNESS_UPDATE.md).

## What the code confirms

1. **The agenda cannot show a full day.** `CalendarSync.kt` stops after three
   events; `config.h` allocates three, and `screen.cpp::renderAgenda` draws only
   the first two unfinished events. There is no browsing cursor. Finished events
   are excluded entirely, and today's list can be displaced by long/all-day events.
2. **Repeated-looking entries have several possible causes.** The phone requests
   a rolling window from 36 hours ago to 36 hours ahead. Recurring occurrences
   can therefore share a title, while the watch provides insufficient date
   context. The query carries no event/calendar identity, no duplicate detection
   and no explicit calendar selection. Copies from multiple calendars may also
   appear. These are code risks; the exact source of the user's duplicate entries
   still needs a comparison of occurrence/calendar IDs on the phone.
3. **Agenda refreshes can mix.** Several service paths can call `pushAgenda`
   concurrently. `AGENDA` immediately clears the watch, then individual indexed
   `EVT` messages fill it. The queue coalesces events by index and has no snapshot
   ID or final commit. Receipts protect individual messages, not a complete list.
   An overlapping refresh or interrupted transfer can leave a partial/mixed list.
4. **Failure and empty are ambiguous.** Query failure can return an empty or partial list;
   missing permission sends no state. The watch can show an old list or "Nothing
   coming up" without explaining the cause. Routine refresh is coupled to the
   30-minute weather loop; timezone changes currently push time alone.
5. **Brightness has no daily schedule or watch page.** The OLED uses the saved
   phone percentage plus its existing curve, dim/AOD states and DND/saver caps.
   A watch-side edit needs synchronization because phone CONFIG currently owns
   the saved percentage. Bottom hold ordinarily navigates home.

Relevant files: Android `CalendarSync.kt`, `BleForegroundService.kt`,
`WatchBleManager.kt`, `WatchProtocol.kt`, `SettingsManager.kt`; firmware
`screen.cpp/.h`, `ble_notify.cpp`, `phone_data.cpp/.h`, `oled_policy.h`,
`display.cpp`, `config.h` and the settings persistence in `smartwatch.ino`.

Android documents an instance as one occurrence, with event ID and occurrence
start/end fields. Its query helper supports visible calendars, and all-day
events are date-based. These support using occurrence identity and local-day
boundaries rather than titles as identity.
[Instances reference](https://developer.android.com/reference/android/provider/CalendarContract.Instances),
[event fields and shared iCalendar UID](https://developer.android.com/reference/android/provider/CalendarContract.EventsColumns).

## 1. Make agenda data trustworthy

- Fetch **today and tomorrow by local calendar-day boundaries**, including
  already-finished events from today. Correctly handle recurring exceptions,
  events spanning midnight, all-day dates, cancelled and declined instances.
- Default to visible calendars and add a calendar selector in the Android app,
  with account/source labels so duplicate subscriptions can be excluded.
- Identify entries by calendar/event/occurrence start. Remove repeated copies of
  the same occurrence; collapse cross-calendar copies only when a shared source
  UID and occurrence establish that they are the same event. Never merge merely
  because two events have the same title. Do this before applying cache limits.
- Serialize calendar refreshes and send a versioned snapshot. Stage and validate
  it on the watch, then replace the displayed list only after the complete batch
  arrives. Reject old snapshot items and make retries idempotent. Calendar traffic
  must still yield to calls and controls.
- Refresh on calendar changes, reconnect, date/timezone changes, local midnight,
  entering browse mode (throttled), and a lightweight five-minute fallback check
  independent of weather. The implementation deliberately resends complete
  bounded windows during that fallback check to recover interrupted transfers.
- Distinguish empty day, permission needed, sync failure, and cached/offline data.
  Keep the last successful list during a failed update and show its date/age.

Use a bounded event cache, initially targeting **32 entries per window**, with
additional windows fetched from the phone when needed. Show total counts and
explicit cache/offline limits; never silently treat overflow as the end of the
day. Verify runtime heap before fixing the final buffer size.

## 2. Make the agenda usable on two buttons

The regular Agenda page summarizes the next timed appointments and today's
event/all-day counts. Hold top to enter a full-day browse view.

Inside browsing:

| Input | Action |
|---|---|
| Tap top | Next event |
| Tap bottom | Previous event |
| Hold top | Switch Today / Tomorrow |
| Hold bottom | Exit browsing to the Agenda summary |
| Top double press | Existing Home shortcut |

Start browsing at the current/next timed event; earlier events remain reachable.
Show date, event position such as `4/12`, start/end time, a readable wrapped title,
location, and all-day/ongoing/finished status. Retain selection by occurrence ID
when a refresh arrives, so the list does not repeatedly jump back to its start.
Keep normal page navigation on the summary. Cache available data for offline
browsing and show a clear message if another window needs the phone.

## 3. Add the brightness page

Place **Brightness last, after Games**, so bottom from Clock opens it directly.
On that page:

- Hold top: raise the saved base brightness by **5 percentage points**.
- Hold bottom: lower it by **5 percentage points**, instead of going home.
- Updated at the user's request: after the first hold step, repeat every 250 ms
  while that same single button remains held; save/sync the final value on release.
  Short taps continue normal page navigation and double top
  remains Home. Both-button USB/pairing behavior remains available.
- Show the base setting, a brightness bar and the current schedule mode, with
  immediate feedback. Indicate a DND or battery-saver cap when it applies.
- Preserve the minimum readable setting and 100% maximum. Save edits on the
  watch and send them to the phone. Reconcile a pending offline watch edit before
  the phone sends CONFIG on reconnect, so it cannot overwrite that edit with an
  older value. A later explicit phone slider change updates the watch normally.

## 4. Time-based brightness

Proposed defaults, relative to the user's saved base setting:

| Watch local time | Adjustment |
|---|---|
| 07:00–10:59 | Base brightness |
| 11:00–14:59 | 15% higher than base, capped at maximum |
| 15:00–18:59 | Base brightness |
| 19:00–06:59 | 20% lower than base, with a readable minimum |

These are relative changes: a base setting of 60 becomes 69 at noon and 48 in
the evening. Blend schedule changes over about ten minutes. Manual button/slider
edits still respond immediately through the existing short transition.

Keep base and scheduled values separate so daily changes never compound or
rewrite the user's choice. Add an Auto schedule toggle in the phone app; default
it on for this requested behavior. Use phone-synced local time, work without a
connection once time is valid, and fall back to base when time is unknown.

DND and saver caps take priority. AOD retains its low ceiling, and schedule
changes must not wake the panel or increase AOD. These are percentage/register
settings, not measured luminance; the watch has no ambient-light sensor.

## Implementation order and acceptance

1. Agenda selection/identity model and snapshot delivery.
2. Agenda browsing, counts, date/status text and error states.
3. Brightness page, persistence and phone/watch reconciliation.
4. Schedule policy, toggle and time-boundary handling.
5. Build the matched phone/firmware update and run regression checks, then deploy
   when the user connects the devices. Completed on 29 October 2026.

Required checks:

- Days with 0, 1, 3, 12, 32 and more-than-cache events; today/tomorrow, all-day,
  recurring exceptions, duplicate copies, legitimate identical titles, edits and
  deletions. Compare a representative full day against the phone Calendar app.
- Overlapping syncs, lost/retried items, reconnect mid-transfer, and phone calendar
  permission/query failure. The watch must retain a consistent prior snapshot.
- Browse controls, stable selection after refresh, long text, offline windows and
  page navigation. Calls must still take priority.
- Both brightness holds, lower/upper limits, persistence, offline edits and a stale
  phone CONFIG after reconnect.
- 06:59/07:00, 10:59/11:00, 14:59/15:00, 18:59/19:00, midnight, timezone change,
  invalid time, DND/saver and sleeping/AOD states. No sudden schedule flash.
- Existing call alerts, games, game-over holds and ten-level maze progression.

Approved scope: this combined agenda and brightness update, including the daily
windows and adjustment amounts, with Brightness moved to the last page.
Installed-build and live navigation checks passed. The user confirmed the later
continuous brightness-hold update works; acceptance of calendar contents and
OLED appearance remains.
