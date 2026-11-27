# Prabhav's Smartwatch — Android design system

## Direction

A personal, calm, fitness-focused companion with a strong daily movement summary,
clear device status, and predictable homes for every setting. Keep Kotlin,
Jetpack Compose, Material 3 and the native CameraX View implementation. Keep all
watch protocols, services, repositories, existing DataStore keys and external
Activity routes. Theme preferences are app-only and excluded from watch CONFIG.

Inspiration: Apple Fitness's activity-first summary, Google Fit's readable goals,
and Material 3 Expressive's deliberate typography, tonal surfaces and shapes.
Show only existing measurements: steps and battery. No invented heart rate,
calories, workouts, distances or battery-life forecasts.

The UI/UX skill's two preset searches returned an unsuitable marketing showcase.
This custom native direction follows the skills' general Android/accessibility
guidance and the actual app inventory.

Sources: https://support.apple.com/en-ie/guide/iphone/iph4c34a8a95/ios,
https://support.google.com/fit/answer/7619539?hl=en-uk,
https://design.google/library/expressive-material-design-google-research.

## Navigation and feature map

| Destination | Features |
|---|---|
| Today | Real daily steps/goal, connection, watch/phone battery, weather refresh, last notification, sync and find-watch shortcuts |
| Activity | Seven-day steps, 48-hour battery history, daily goal slider/presets and units |
| Watch | Connection/retry/paired/Bluetooth settings, watchface/brightness/auto schedule/vibration/AOD/timeout, agenda permission/calendar selection/refresh, camera permission/overlay/open, button guide, firmware picker/confirmation/progress |
| Settings | App appearance, wallpaper colors, notification access/app filters/search/defaults, DND, weather coordinates/location/auto location, resync, diagnostics/test message/find/vibrate/reset, troubleshooting, Android app permissions |

Each detail has a visible Back action; tab/detail/form/scroll state survives
normal configuration changes. Existing callback behavior and data are retained.

## Tokens

- Light: ivory `#F6F7F0`, white cards, forest `#216142`, ink `#18221B`.
- Dark: charcoal `#101713`, cards `#19231D`, mint `#B9E6A8`, text `#E6EDE3`.
- Supporting indigo/amber for meaningful secondary/status roles.
- Semantic Material color roles everywhere; optional wallpaper colors on 12+.
- System sans-serif; 32sp page title, 24sp highlights, 16sp body, 14sp support,
  12sp minimum chart labels. Tabular metric figures.
- Spacing 4/8/12/16/24/32dp; phone gutter 20dp, wide gutter 32dp.
- Radius 12dp controls, 20dp small surfaces, 28dp cards, 32dp hero.
- No gradients, emoji icons, stock photography or decorative fake metrics.

## Interaction and verification

Four labeled bottom destinations on phones, navigation rail on wider layouts.
At enlarged text sizes, compact/short windows use a native scrollable navigation
drawer with a compact landscape header to retain full-size targets and labels.
Constrain tablet reading width. Native controls, ripples and visible focus;
48dp minimum targets; wrapping text and labels/selected/expanded semantics.
Text contrast >=4.5:1 in both themes, meaningful controls >=3:1. Charts have
descriptive summaries. Motion follows system animation settings. Empty, offline,
loading and error states retain recovery actions.

Implement theme/components → navigation/Today → Activity → Watch/details →
Settings/camera. Build and run existing regressions; check both themes, 375dp,
landscape, tablet, large font and disabled motion. Preserve user data during QA.
