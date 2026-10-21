// =============================================================================
// button_test_advanced.ino
//
// This test sketch accurately simulates the environment of your smartwatch
// firmware. It includes ESP32-C3 Automatic Light Sleep (the root cause of the
// spurious edges).
//
// Change SIMULATE_BUG to true to reproduce your exact error logs.
// Change it to false to see the fix working in the same environment.
// =============================================================================

#include "esp_pm.h"
#include "esp_sleep.h"
#include <Arduino.h>

#define PIN_BUTTON 2 // D0 = GPIO2 on XIAO ESP32C3 (D3/GPIO5 is now the MPU6050 INT)

// Set to true to replicate the bug (spurious edges on wake from light sleep)
// Set to false to run the fixed logic with dead-time filtering
#define SIMULATE_BUG true

// ---- State Machine Variables ------------------------------------------------

static int lastFlickerableState = HIGH;
static int stableState = HIGH;
static uint32_t lastDebounceTime = 0;
static uint32_t pressTime = 0;
static uint32_t lastReleaseTime = 0;
static bool waitingForDoubleClick = false;
static bool longPressEmitted = false;

#if SIMULATE_BUG
static const uint32_t DEBOUNCE_MS = 20; // The old debounce time
#else
static const uint32_t DEBOUNCE_MS = 35; // The fixed debounce time
#endif
static const uint32_t DOUBLE_CLICK_MS = 300;
static const uint32_t BUTTON_LONG_PRESS_MS = 1000;
static const uint32_t WAKE_DEAD_TIME_MS = 50;

static volatile uint32_t lastWakeMs = 0;

// To replicate your raw logging format
static uint32_t rawStateChangeTime = 0;
static int rawLastPinState = HIGH;

void IRAM_ATTR buttonISR() { lastWakeMs = millis(); }

void setup() {
  Serial.begin(115200);
  delay(2000); // Wait for serial monitor
  Serial.println("\n==============================================");
  Serial.println("=== Advanced Button Test (Light Sleep Env) ===");
  Serial.printf("Mode: %s\n", SIMULATE_BUG ? "BUG REPRODUCTION (Unfiltered)"
                                           : "FIXED (Dead-time Filtered)");
  Serial.println("==============================================\n");

  // 1. Enable Automatic Light Sleep (replicates smartwatch.ino)
#if defined(CONFIG_PM_ENABLE)
  esp_pm_config_t pm_config = {
      .max_freq_mhz = 160, .min_freq_mhz = 80, .light_sleep_enable = true};
  esp_pm_configure(&pm_config);
  Serial.println("[PM] Automatic Light Sleep enabled");
#else
  Serial.println(
      "[PM] WARNING: CONFIG_PM_ENABLE not defined, sleep won't activate.");
#endif

  // 2. Button Setup
  pinMode(PIN_BUTTON, INPUT_PULLUP);

#if SIMULATE_BUG
  // The old way: CHANGE interrupt, which caused noise
  attachInterrupt(digitalPinToInterrupt(PIN_BUTTON), buttonISR, CHANGE);
#else
  // The fixed way: FALLING interrupt, just for timestamp
  attachInterrupt(digitalPinToInterrupt(PIN_BUTTON), buttonISR, FALLING);
#endif

  // Configure GPIO wakeup
  gpio_wakeup_enable((gpio_num_t)PIN_BUTTON, GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();

  Serial.println("System ready. Press the button.\n");
}

void loop() {
  uint32_t now = millis();
  int currentPinRaw = digitalRead(PIN_BUTTON);

  // --- RAW DEBUG LOGGING (Matches your original issue report) ---
  if (currentPinRaw != rawLastPinState) {
    uint32_t heldFor = now - rawStateChangeTime;

    if (currentPinRaw == LOW) {
      Serial.printf("[%lu ms] ↓ PRESSED  (Pin LOW)  | Held state for: %lu ms\n",
                    now, heldFor);
    } else {
      Serial.printf("[%lu ms] ↑ RELEASED (Pin HIGH) | Held state for: %lu ms\n",
                    now, heldFor);
    }

    // Detect the exact bounce condition that was failing
    if (heldFor < 10) {
      Serial.println("  >>> WARNING: VERY FAST BOUNCE OR NOISE DETECTED! <<<");
    }

    rawLastPinState = currentPinRaw;
    rawStateChangeTime = now;
  }

  // --- DEAD-TIME FILTERING ---
#if !SIMULATE_BUG
  if (lastWakeMs > 0 && (now - lastWakeMs) < WAKE_DEAD_TIME_MS) {
    // We are within 50ms of waking up from sleep.
    // Ignore all pin activity to block the phantom edges.
    lastFlickerableState = currentPinRaw;
  } else
#endif
  {
    // --- DEBOUNCE LOGIC ---
    if (currentPinRaw != lastFlickerableState) {
      lastDebounceTime = now;
      lastFlickerableState = currentPinRaw;
    }

    if ((now - lastDebounceTime) >= DEBOUNCE_MS) {
      if (currentPinRaw != stableState) {
        stableState = currentPinRaw;

        if (stableState == LOW) {
          pressTime = now;
          longPressEmitted = false;
        } else {
          if (!longPressEmitted && pressTime > 0) {
            uint32_t holdTime = now - pressTime;
            if (holdTime >= DEBOUNCE_MS) {
              if (waitingForDoubleClick &&
                  (now - lastReleaseTime <= DOUBLE_CLICK_MS)) {
                Serial.println("\n✅ EVENT: DOUBLE CLICK\n");
                waitingForDoubleClick = false;
              } else {
                waitingForDoubleClick = true;
                lastReleaseTime = now;
              }
            }
          }
          pressTime = 0;
        }
      }
    }

    if (stableState == LOW && !longPressEmitted && pressTime > 0) {
      if (now - pressTime >= BUTTON_LONG_PRESS_MS) {
        longPressEmitted = true;
        waitingForDoubleClick = false;
        Serial.println("\n✅ EVENT: LONG PRESS\n");
      }
    }

    if (waitingForDoubleClick && (now - lastReleaseTime > DOUBLE_CLICK_MS)) {
      waitingForDoubleClick = false;
      Serial.println("\n✅ EVENT: SINGLE CLICK\n");
    }
  }

  // Yield to FreeRTOS to trigger Automatic Light Sleep
  // This is the CRITICAL line that causes the hardware to sleep
  // and induces the spurious edges when it wakes up.
  delay(10);
}
