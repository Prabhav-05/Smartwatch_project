#pragma once
#include <stdint.h>

// =============================================================================
// config.h — All user-tunable constants for DIY Smartwatch
// Edit this file to match your hardware and preferences.
// =============================================================================
// The watch has no WiFi code: time and weather are pushed by the phone over
// BLE (see protocol_parse.h for the message format).

// --- GPIO Pin Assignments ----------------------------------------------------
// I2C: SDA = D4 (GPIO6), SCL = D5 (GPIO7) — shared by OLED + RTC + MPU6050
// Buttons: top = D10 (GPIO10) — free, no boot role (avoid D8/D9: strapping)
//          bottom = D0 (GPIO2) — strapping pin; fine as long as it isn't held during reset
// Battery: D1 (GPIO3) — Safe ADC1 channel
// Motor: D7 (GPIO20) - UART0 RX by default, unused here (Serial is USB)
// Motion INT: D3 (GPIO5)
#define PIN_BUTTON 10     // D10 = GPIO10, top button
#define PIN_BUTTON2 2     // D0 = GPIO2, bottom button
// Only GPIO0-5 can wake the C3 from deep sleep: of the two, the bottom one.
#define PIN_WAKE_BUTTON PIN_BUTTON2
// PIN_BATTERY_ADC: battery+ → 68k → D1 → 68k → GND, a 2:1 divider
// (blue-gray-orange-gold, ±5%): 4.2 V full → 2.1 V at the pin, ~30 µA drain.
// Comment this out if the divider is ever removed — a floating pin reads
// garbage (the code also rejects readings that can't be a LiPo).
#define PIN_BATTERY_ADC 3 // D1 = GPIO3
#define PIN_MOTOR 20      // D7 = GPIO20
// The motor was taken out for space. 0 = every vibration is a silent no-op and
// PIN_MOTOR is left alone; set 1 again if a motor is fitted.
#define MOTOR_ENABLED 0
#define PIN_MOTION_INT 5  // D3 = GPIO5

#ifndef PIN_BATTERY_ADC
#define PIN_BATTERY_ADC -1
#endif
#define BATTERY_DIVIDER_RATIO   2       // battery mV = pin mV × this
#define BATTERY_SAMPLE_MS       60000   // steady-state sampling period
#define BATTERY_FAST_SAMPLE_MS  4000    // first minute after boot
#define BATTERY_PLUG_CHECK_MS   2000    // quick look for a charger (a computer only retries USB for seconds)
#define BATTERY_PLUG_JUMP_MV    40      // a rise this sudden = charger connected
#define BATTERY_SAVER_ON_PCT    15      // auto battery saver at/below this…
#define BATTERY_SAVER_OFF_PCT   20      // …until back above this (or charging)
#define PHONE_LOW_BATT_PCT      15      // one-time heads-up on the watch

// --- Power ---------------------------------------------------------------------
// See power.h and docs/POWER.md. With the PlatformIO build (env:xiao) the chip
// light-sleeps whenever nothing is running; the stock Arduino core can't, so
// there it just stays awake at CPU_FREQ_MHZ.
// 80 MHz is the lowest the BLE radio supports (light sleep drops to the 40 MHz
// crystal in between). Set back to 160 if Bluetooth ever misbehaves.
#define CPU_FREQ_MHZ            80
#define LOOP_MAX_IDLE_MS        30000   // loop() runs at least this often
#define BOOT_AWAKE_MS           15000   // no light sleep right after boot (USB flashing)
#define USB_AWAKE_AFTER_PLUG_MS 10000   // short discovery window after a possible plug-in
#define USB_HOST_GONE_MS        3000    // host missing this long in a row = unplugged
#define USB_MODE_MS             600000  // both buttons held: stay awake for USB
#define USB_MODE_HOLD_MS        2000    // …after holding both buttons this long

// Deep sleep when the watch isn't being worn (no Bluetooth, ~0.5 mA). The top
// bottom button or picking the watch up (working INT required) wakes it.
#define OFFWRIST_SLEEP_MS       (30UL * 60UL * 1000UL)  // still this long → deep sleep
#define NIGHT_SLEEP_MS          (10UL * 60UL * 1000UL)  // …or this long inside the DND window
#define WORN_DEVIATION_MG       60      // smaller wobbles than this = lying still

#define BLE_TX_POWER_DBM        3       // default was +9 dBm; plenty for a pocket
#define BLE_ADV_FAST_MS         60000   // fast advertising this long after a disconnect…
#define BLE_ADV_FAST_UNITS      160     // …100 ms (0.625 ms units)…
// …then 318.75 ms. Android reconnects to a paired watch with a low-duty
// background scan: at 1 s adverts it took minutes to find the watch, at
// ~320 ms (Apple's recommended reconnect interval) it's seconds.
#define BLE_ADV_SLOW_UNITS      510
// After BLE_ADV_IDLE_MS without the phone, drop to ~1 s adverts: the phone
// is clearly away, and each advert wakes the radio.
#define BLE_ADV_IDLE_MS         (15UL * 60UL * 1000UL)
#define BLE_ADV_IDLE_UNITS      1636    // 1022.5 ms
// Once the link has been quiet for BLE_IDLE_AFTER_MS the watch asks the phone
// for a slower connection: 240–300 ms with latency 2, so the radio wakes
// about once every 0.7–0.9 s instead of every ~0.1 s (Android's "low power").
// Within Apple's accessory rules (interval × (latency + 1) ≤ 2 s).
#define BLE_IDLE_AFTER_MS       25000
#define BLE_IDLE_MIN_UNITS      192     // 240 ms (1.25 ms units)
#define BLE_IDLE_MAX_UNITS      240     // 300 ms
#define BLE_IDLE_LATENCY        2
#define BLE_IDLE_TIMEOUT_UNITS  600     // 6 s supervision timeout (10 ms units)

// --- LEDC PWM for vibration motor --------------------------------------------
// 10 kHz is a good tradeoff between noise and motor response for a tiny ERM.
#define MOTOR_PWM_LEDC_FREQ  10000
#define MOTOR_PWM_LEDC_RES   8          // 8-bit -> 0..255
#define MOTOR_PWM_DUTY_MAX  255

// --- OLED Display ------------------------------------------------------------
// Real panel resolution: 128x96 on an SSD1327 (128x128 controller RAM).
// Keep all Y coordinates within 0-95.
#define OLED_WIDTH 128
#define OLED_HEIGHT 96
#define OLED_ADDR 0x3C
#define OLED_I2C_HZ 400000UL   // SSD1327, DS3231 and MPU6050 all support 400 kHz

// 4-bit grayscale levels used by the UI (0 = off, 15 = brightest).
#define GRAY_OFF 0
#define GRAY_DIM 3
#define GRAY_MID 7
#define GRAY_HI  15

// --- RTC & Motion Sensor -----------------------------------------------------
#define USE_DS3231 0           // 1 if a DS3231 is fitted (then tie the MPU's AD0 to 3.3V)
#define RTC_ADDR 0x68          // optional DS3231
#define MPU6050_ADDR 0x68      // AD0 unconnected or low (the GY-521 pulls it down)
#define MPU6050_ADDR_ALT 0x69  // AD0 tied to 3.3V: only needed next to a DS3231

// --- BLE UUIDs (must match Android app exactly) ------------------------------
#define BLE_DEVICE_NAME "Prabhav's Smartwatch"
#define BLE_SERVICE_UUID "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
#define BLE_CHAR_UUID "beb5483e-36e1-4688-b7f5-ea07361b26a8"           // RX from phone (text messages)
#define BLE_CHAR_MEDIA_UUID "c0b8e722-1d54-47b2-859a-1dc4638794c4"     // TX to phone (command bytes)
#define BLE_CHAR_OTA_UUID "b9f1c3a2-6e4d-4b8a-9f2c-1d3e5a7c9b01"       // firmware updates (ota.h), encrypted
#define BLE_MTU 247
#define BLE_RX_QUEUE_DEPTH 8     // messages buffered between BLE task and loop()
#define BLE_RX_MAX_LEN 255       // longest message kept (phone caps at 240 bytes)
#define NVS_NAMESPACE "diy_sw_v1"

// --- Notifications -----------------------------------------------------------
#define NOTIFICATION_TIMEOUT_MS 8000 // popup auto-dismiss (the screen stays bright meanwhile)
#define NOTIF_HISTORY_SIZE 5         // kept for the Alerts page
#define NOTIF_BUZZ_COOLDOWN_MS 5000  // bursts (e.g. a photo dump) buzz once, not per message
#define CALL_TIMEOUT_MS 60000        // call screen gives up if CALL|0 never comes (link lost)
// Screen flash: stands in for the vibration motor. Bursts of inverted,
// full-contrast frames; the app's vibration slider at 0 turns it off.
#define FLASH_PHASE_MS      140      // each on / off phase of a burst
#define FLASH_REPEAT_MS     1500     // gap between bursts while a call rings
#define MOVE_ALERT_TIMEOUT_MS 45000    // move reminder auto-dismiss
#define ALERT_TIMEOUT_MS    60000    // timer / move alerts close themselves after this

// --- Stopwatch, timer, move reminder (timers.cpp) ------------------------------
#define TIMER_PRESETS_MIN   {1, 2, 3, 5, 10, 15, 20, 30, 45, 60}
#define TIMER_DEFAULT_PRESET 3       // index into the list: 5 min
#define MOVE_REMINDER_ENABLED 1
#define MOVE_REMINDER_MS    (50UL * 60UL * 1000UL)  // this long without moving…
#define MOVE_ACTIVE_STEPS   100      // …where moving = this many steps
#define MOVE_HOURS_FROM     8        // only between these hours (and outside DND)
#define MOVE_HOURS_TO       21

// --- Navigation / agenda from the phone ------------------------------------------
#define NAV_STALE_MS        (10UL * 60UL * 1000UL)  // no NAV| update this long = over
#define AGENDA_MAX          3

// --- Gesture Settings --------------------------------------------------------
// A detected shake is only honored for this long. Without a freshness window a
// stale shake would dismiss the *next* notification on its first tick.
#define SHAKE_MAX_AGE_MS 1500
#define SHAKE_DEVIATION_MG 2000      // |a| spike above the gravity baseline

// --- Vibration Motor ---------------------------------------------------------
#define MOTOR_PULSE_MS 250 // vibration pulse duration (200–300ms range)

// --- Pedometer ---------------------------------------------------------------
#define DEFAULT_STEP_GOAL     8000
// A step = a peak of |a| above the gravity baseline (motion_algo.cpp). Peaks
// only count in a rhythm: STEP_CONFIRM of them with steady spacing, then all
// at once and the rest of the walk live. Tuned with the recorder (POWER.md).
#define STEP_MIN_MG           180    // lowest peak that can be a step
#define STEP_PEAK_FRAC_PCT    40     // threshold: this % of the recent step height
#define STEP_MIN_MS           250    // closer peaks are the same step
#define STEP_MAX_MS           2000   // a longer gap ends the walk
#define STEP_RHYTHM_PCT       35     // spacing may vary this much step to step
#define STEP_CONFIRM          6      // steps in rhythm before any count
#define STEP_LENGTH_CM        75     // for the distance estimate
#define STEP_REPORT_MIN_MS    30000  // throttle step reports to the phone
// Uncomment to print accel magnitude/deviation over Serial for threshold tuning.
// #define MOTION_TUNE

// --- Motion sampling (MPU6050 FIFO) ------------------------------------------
// The MPU6050 samples the accelerometer at 25 Hz into its own 1 KB FIFO
// (~6.8 s of data), so the ESP32 can sleep and read it in batches instead of
// waking 25 times a second.
#define MOTION_SAMPLE_HZ        25

// Tilt Maze axes relative to the OLED. Change these if the MPU board is rotated.
#define GAME_TILT_SWAP_XY       0
#define GAME_TILT_INVERT_X      0
#define GAME_TILT_INVERT_Y      0
#define MOTION_ACTIVE_READ_MS   250    // batch period while moving / screen on
#define MOTION_STILL_READ_MS    4000   // batch period while still (FIFO holds 6.8 s)
#define MOTION_STILL_READ_NOINT_MS 1000 // the same without a working INT wire
#define MOTION_STILL_AFTER_MS   10000  // no movement this long → still mode
// Motion-detect interrupt: wakes the ESP32 when a still watch starts moving
// (and from deep sleep). 2 mg/LSB → 80 mg.
#define MOTION_WAKE_THRESHOLD   40

// --- Raise to wake -------------------------------------------------------------
// The screen wakes when the watch turns into the position you hold it in to
// read it and settles there. That position is learned from button presses (you
// are looking at the screen when you press one), so it works on either wrist.
#define RAISE_VIEW_COS_PCT      87     // within ~30° of the viewing position
#define RAISE_AWAY_COS_PCT      64     // came from > ~50° away…
#define RAISE_WINDOW_MS         1500   // …within this long
#define RAISE_SETTLE_MS         240    // and held steady this long
#define RAISE_SETTLE_WALK_MS    400    // longer while walking: arm swings pass through it
// Wrist down: after a raise wake, the screen sleeps once the watch has been
// this far from the viewing position (cos ×100) for this long. Button presses,
// notifications and calls keep it on.
#define WRIST_DOWN_COS_PCT      64
#define WRIST_DOWN_MS           500
// Flick: while looking at the screen, a quick roll away (past this cos ×100)
// and back within FLICK_MAX_MS dismisses what's on top / skips the track.
#define FLICK_AWAY_COS_PCT      50
#define FLICK_MAX_MS            450
// Uncomment to print the gravity vector + viewing-angle cosine (×100).
// #define RAISE_TUNE

// --- DND (Android app is authoritative for blocking; the watch only shows the
//     "DND" glyph when this flag is on after a CONFIG sync) -------------------
#define DEFAULT_DND_ENABLED     0

// --- Watchface style IDs (match Android app 0..3 exactly) --------------------
#define WATCHFACE_DIGITAL  0     // big time, date, weather + steps row
#define WATCHFACE_MINIMAL  1     // huge time, date only
#define WATCHFACE_CLASSIC  2     // analog hands
#define WATCHFACE_BOLD     3     // stacked hours/minutes with side info
#define WATCHFACE_COUNT    4

// --- Default user-facing dynamic values (overridden by NVS if present) ------
#define DEFAULT_VIBRATION_PCT   70   // 0..100%
#define DEFAULT_BRIGHTNESS_PCT  70   // 0..100%, perceptual SSD1327 current curve; 0 is minimum readable
#define DEFAULT_UNITS_IMPERIAL  0    // 0 = metric °C/km, 1 = imperial °F/mi

// --- Timing ------------------------------------------------------------------
#define CLOCK_RENDER_MS        1000                      // clock redraw cadence
#define WEATHER_STALE_MS       (3UL * 60UL * 60UL * 1000UL) // flag weather older than 3 h
#define SYNC_REQUEST_TIMEOUT_MS 10000                    // "Updating…" gives up after this
#define BLE_HELLO_DELAY_MS     2000                      // wait for phone to subscribe

// --- Button Timings ----------------------------------------------------------
#define BUTTON_LONG_PRESS_MS   700   // hold time for the page action / home
#define DOUBLE_PRESS_MS        400   // two top presses this close = home
#define STEPS_RESET_CONFIRM_MS 3000  // second hold within this resets steps

// --- Display Auto-Dim --------------------------------------------------------
//   Active → user brightness (button press, notification, raise to wake)
//   Dim    → 20% of that after displayDimTimeoutMs of no activity
//   AOD    → DISPLAY_CONTRAST_AOD, stripped clock with pixel shift
//   Off    → panel off (AOD disabled, battery saver, night, or lying still)
// The first button press while in AOD only wakes — it does NOT navigate.
// The OLED is the biggest single load when lit, so the bright phase is short:
// 5 s bright, 2 s dim, then AOD/off (the app's "Screen timeout" sets the 5 s).
#define DISPLAY_CONTRAST_AOD     3
#define DEFAULT_DISPLAY_DIM_TIMEOUT_MS   5000  // 5 s idle → dim
#define DISPLAY_AOD_AFTER_DIM_MS 2000          // AOD / off this long after dim
#define CAMERA_PAGE_IDLE_MS      60000         // camera page stays awake longer
#define SAVER_DIM_TIMEOUT_MS     3000          // battery saver caps the bright time

// AOD modes (set from the app, see AodMode in protocol_parse.h)
#define DEFAULT_AOD_MODE         1                          // AOD_SMART
#define SMART_STILL_OFF_MS       (10UL * 60UL * 1000UL)     // Smart: off after 10 min still
#define ALWAYS_STILL_OFF_MS      (10UL * 60UL * 1000UL)     // Always: 10 min still

// --- Always-On Display (AOD) -------------------------------------------------
#define AOD_SHIFT_RANGE       4     // max px shift in any direction (±4px)
#define AOD_SHIFT_INTERVAL_MS 60000 // shift position every minute (with the AOD redraw)

// Dynamic (extern) variables — settable by BLE CONFIG sync, backed by NVS.
extern int      displayDimTimeoutMs;
extern int      phoneBatteryLevel;     // -1 if unknown
extern bool     phoneCharging;
extern int      watchBatteryPct;       // -1 if unknown, 0..100 otherwise
extern bool     watchCharging;         // best guess, see battery.cpp
extern uint8_t  aodMode;               // AodMode
extern int16_t  dndStartMin;           // DND window from the app, minutes of day (-1 = unset)
extern int16_t  dndEndMin;
extern uint32_t stepsToday;            // steps since last midnight
extern uint16_t stepGoal;              // pedometer goal (default DEFAULT_STEP_GOAL)
extern uint8_t  vibrationPct;          // 0..100 motor intensity
extern uint8_t  brightnessPct;         // 0..100 maps to OLED contrast
extern bool     dndEnabled;            // DND schedule enabled in the app
extern uint8_t  watchfaceStyle;        // WATCHFACE_*
extern bool     unitsImperial;         // true => °F / mi

// Persist user settings + step counter to flash (smartwatch.ino). Call from
// loop() context only.
void nvsPersistAll();

// Rescan the I2C bus and log SDA/SCL levels (smartwatch.ino; serial 'i').
void i2cDiagnostics();
// Restart the I2C driver: for chips that answer their address while every
// transfer to them fails (smartwatch.ino explains).
void i2cRestart();
