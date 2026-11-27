#pragma once
#include <stdint.h>

// =============================================================================
// power.h — loop() sleep scheduling, light sleep, deep sleep
// =============================================================================
// Three layers (docs/POWER.md has the numbers):
//
// 1. loop() never polls. Each module asks for its next turn with
//    powerWakeWithin(ms); powerIdle() at the end of loop() blocks until the
//    soonest of those, or until a button, the motion interrupt or a Bluetooth
//    message calls powerNotify*().
//
// 2. Automatic light sleep. With the PlatformIO build (env:xiao) ESP-IDF power
//    management is compiled in: whenever every task is blocked the chip
//    light-sleeps (~2–3 mA with the phone connected instead of ~20 mA), and
//    the Bluetooth controller wakes it for each connection event. Anything
//    that must keep running holds a lock: the motor PWM, and USB while a
//    computer may be attached (the USB serial port stops in light sleep).
//    The stock Arduino core has none of this; there the chip just idles.
//
// 3. Deep sleep when the watch isn't worn: still for OFFWRIST_SLEEP_MS
//    (NIGHT_SLEEP_MS inside the DND window) → state saved, panel off,
//    Bluetooth off, only the RTC and the MPU's motion detector running. The
//    bottom button or picking the watch up reboots it; setup() then skips the
//    splash and the boot buzz.

void powerSetup();               // first thing in setup()
bool powerWokeFromDeepSleep();   // this boot is a wake from deep sleep
bool powerWokeByButton();        // …and the bottom button did it (else movement)
bool powerLightSleepEnabled();   // configured; does not measure actual sleep residency

// ---- loop() scheduling (main task) ------------------------------------------
void powerWakeWithin(uint32_t ms);  // run loop() again within ms
void powerIdle();                   // end of loop(): sleep until there is work
void powerNotify();                 // wake loop() now (any task)
void powerNotifyFromIsr();          // wake loop() now (from an interrupt)

// ---- Keep-awake locks -----------------------------------------------------------
enum PowerLock : uint8_t {
  PWR_LOCK_MOTOR,  // LEDC PWM stops in light sleep
  PWR_LOCK_USB,    // USB serial stops in light sleep
  PWR_LOCK_OTA,    // a firmware update is coming in
  PWR_LOCK_COUNT
};
void powerLock(PowerLock lock, bool hold);

// ---- USB ------------------------------------------------------------------------
// Stay awake for at least ms so a computer can enumerate the watch (called
// when a charger seems to have been plugged in).
void powerUsbStayAwake(uint32_t ms);
// Both buttons held: stay awake for USB_MODE_MS (for flashing on battery).
void powerStartUsbMode();

// ---- Deep sleep + stats -----------------------------------------------------------
void powerTick();        // every loop(): deep-sleep decision, USB lock, stats
void powerPrintStats();  // serial 'P'
const char *powerResetReasonName();  // why the chip last reset, in words
uint32_t powerLoopWakes();  // loop() passes since boot

// ---- Bench tests (serial commands, see buttonTick) -----------------------------
// 'z': light sleep for ms even with USB attached (serial is gone meanwhile).
void powerSleepTest(uint32_t ms);
// 'Z': deep sleep now (wake: bottom button, movement with a working INT, or reset).
void powerDeepSleepNow();
