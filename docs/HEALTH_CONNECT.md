# Watch steps → Health Connect → Google Fit

Android companion 1.4.0 adds optional step sharing through Android's built-in
Health Connect API (Android 14+). Older Android versions retain local steps and
show an explanatory unavailable state. The app keeps its existing SDK/toolchain;
no external health SDK, Google account login or firmware change is required.

Open **Settings → Health Connect** (also available in Activity), choose
**Connect Health Connect**, and grant permission to write steps. Then enable
**Profile → Settings → Sync Fit with Health Connect** in Google Fit and allow it
to read steps. Other apps need their own Health Connect integration and access.
Source priority can be configured in Health Connect when phone steps overlap.

The app exports the current available watch daily total from local midnight to
the report time. One client record ID per local date and increasing versions
update that record instead of adding repeated daily totals. It writes only
positive current-day values, preserves the exported high-water count across a
watch reset, skips unchanged automatic reports and retries on a new report,
app start or manual sync. A manual retry can restore a record deleted externally.
Counter resets can undercount subsequent activity until the counter catches up;
this export does not invent extra steps or treat resets as extra activity.

Only step-write permission is requested. No other apps' health data is read.
Health writes run after the existing local step save; errors do not interrupt
BLE operation. Sharing is off until the user explicitly connects. Pause stops
future exports; records already shared can be removed in Health Connect.
Permission revocation is checked before each export. The app includes a native
permission-usage/privacy rationale page describing these behaviors.

Historical daily totals are not backfilled because they lack report timestamps.
This is daily step sharing, not minute-level exercise, calorie, distance, sleep
or heart-rate data. Google Fit controls its own import and presentation; granting
our permission alone does not enable Fit's reading permission.

References: [Android setup](https://developer.android.com/health-and-fitness/health-connect/get-started),
[step records](https://developer.android.com/health-and-fitness/health-connect/write-data),
[Google Fit setup](https://support.google.com/fit/faq/6108483?hl=en).

Validation: 47 JVM tests and 12 emulator tests pass, including native Health
Connect insertion on repeated syncs. Debug APK, build/lint and UI-test logs, and
SHA-256 are archived in `diagnostics/releases/android-1.4.0/`. Phone permission
and Google Fit read access require the user’s opt-in.
