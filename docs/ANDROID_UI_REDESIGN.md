# Android companion redesign — 1.3.0

The companion keeps its existing Kotlin, Jetpack Compose and Material 3 stack.
The remote camera keeps its native Android Views and CameraX controller. There
is no framework migration, protocol change or firmware requirement.

## Design and organization

The design uses a clear daily movement summary, tonal rounded surfaces, native
controls and a consistent system sans-serif type scale. Light mode uses warm
ivory and forest green; dark mode uses charcoal and mint. Android 12+ wallpaper
colors are optional. Gradients and invented fitness measurements are absent.

The direction was proposed before implementation, using both installed
`ui-ux-pro-max` and `mobile-android-design` skills. The preset search returned a
marketing layout; the custom native design follows the skills' accessibility,
theming and Android component guidance. The master specification is
[design-system/prabhav-smartwatch/MASTER.md](../design-system/prabhav-smartwatch/MASTER.md).
References: [Apple Fitness summaries](https://support.apple.com/en-ie/guide/iphone/iph4c34a8a95/ios),
[Google Fit goals](https://support.google.com/fit/answer/7619539?hl=en-uk), and
[Material 3 Expressive](https://design.google/library/expressive-material-design-google-research).

| Destination | Features retained and organized |
|---|---|
| Today | Daily steps and goal, connection status, watch and phone battery, sync/find-watch actions, weather refresh and recent notification |
| Activity | Seven-day step chart, battery history, goal slider/presets and units |
| Watch | Device overview, connection/retry/paired/Bluetooth actions, watchfaces/brightness/schedule/vibration/AOD/timeout, calendars and watch guide, camera setup/open and firmware update |
| Settings | App appearance, notification access/filters/search/defaults, DND, weather coordinates/location permissions, help/app permissions and diagnostic controls |

Each detail has a Back action. Tabs retain scroll positions, and detail forms
retain their drafts through navigation/configuration changes. Wide layouts use
a navigation rail. Compact layouts use four labeled bottom destinations.
At enlarged text sizes, compact or short landscape windows use a scrollable
native navigation drawer so labels and 48dp touch targets remain readable.

## Implementation boundaries

- Existing ViewModel setters, service callbacks and external camera/settings
  Activity routes are retained. The MainActivity lifecycle, permission and
  foreground-service startup code matches the pre-redesign baseline.
- Existing DataStore preference names, step/battery history formats and the
  `watchSettingsFlow` mapping are preserved. New `app_theme` and `dynamic_colors`
  keys control phone presentation only and never enter watch CONFIG.
- BLE transport, calls, notifications, media, calendar sync, weather networking
  and OTA business logic were not changed for this redesign.
- Phone battery is observed read-only from Android's battery broadcast; the
  older cached phone-battery flow was not populated by the service.
- Screen timeout is under Display. Weather coordinates are under Weather
  location, with inline validation. DND uses native Material time entry.
- The camera's capture/save/controller logic is retained. Its controls have
  larger targets, native ripple feedback and a readable viewfinder overlay.

## Accessibility and states

Semantic color roles support both themes. Normal text pairs meet a 4.5:1
contrast threshold in the instrumented theme test. Native controls have labels,
selection/expanded state and 48dp targets. Charts provide descriptive summaries.
Large text switches dense metrics/options into more spacious arrangements.
Transitions follow system animation settings. Unknown activity remains unknown;
it is not rendered as an invented zero reading. Cached watch battery is labeled
as last reported. Offline quick actions are disabled with the connection state
visible above them.

## Verification and artifacts

Verification uses the isolated `SmartwatchUiReview` Android 14 ARM64 emulator,
as requested. The owner's phone data is untouched. Populated screen reviews use
explicit sample preferences/history in that emulator; these fixtures are not
compiled into the application or presented as live measurements.

An upgrade test installs the previous 1.2.0 APK, populates an emulator-only
fixture, then updates to 1.3.0 with `install -r`. The tested preferences, calendar
selection, notification filters and histories survive unchanged. The report is
`diagnostics/ui-redesign/upgrade-verification.json`.

Build and emulator verification results, reviewed screen captures and artifact
hashes are recorded with the delivery under `diagnostics/ui-redesign/`.
The executable review driver in that directory explicitly rejects physical
device serials.

| Check | Result |
|---|---|
| Debug app and instrumentation APK build | Passed |
| Existing JVM regressions | 43 passed, no failures |
| Compose instrumentation tests | 9 passed: navigation/details, reconnect callback, theme persistence, draft retention, brightness binding, theme contrast, CONFIG isolation, DND cancel and enlarged-text navigation |
| Android lint | Passed with no errors; 107 warnings including dependency/target SDK updates, localization, API constants and code conventions |
| Upgrade from 1.2.0 (3) to 1.3.0 (4) | All seeded preference/history fields preserved |
| Visual review | Light/dark, 375dp, 200% text, landscape, tablet rail and disabled system animations |
| Native CameraX | Viewfinder opened, cameras switched and a photo saved in the emulator |

Delivery files:

- [Android 1.3.0 debug APK](../diagnostics/releases/android-1.3.0/SmartWatchCompanion-1.3.0-debug.apk)
- [Screenshot gallery](../diagnostics/ui-redesign/index.html), with sample-data labels
- [Validation and SHA-256 report](../diagnostics/ui-redesign/validation.json)
- [Upgrade preservation report](../diagnostics/ui-redesign/upgrade-verification.json)

Build/test/lint logs and unit-test XML reports are archived alongside the gallery
in `diagnostics/ui-redesign/logs/`. The package remains a debug build with the
existing application ID and debug signing identity, allowing an in-place update.

Live watch reconnection/calls/OTA are not simulated by the UI emulator. The
existing protocol/business regressions cover their unchanged policies; a phone
and watch check can follow the user's later installation.

## Color customization — 1.3.1

App appearance now offers Forest, Ocean, Lavender, Rose, Amber and Teal. Each has
light/dark primary and container roles; neutral surfaces and status colors remain
consistent. Choosing a preset disables wallpaper colors and persists the app-only
`app_accent` preference. Wallpaper colors can be re-enabled at any time.
All preset accent text pairs are checked at a minimum 4.5:1 contrast ratio.
