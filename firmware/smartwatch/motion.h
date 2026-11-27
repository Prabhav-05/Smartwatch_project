#pragma once
#include <stdint.h>
#include <stdbool.h>

// =============================================================================
// motion.h — MPU6050: batched sampling, steps, raise to wake, not-worn detection
// =============================================================================
// MPU6050 at I2C 0x68 (AD0 unconnected); 0x69 (AD0 -> 3.3V) also works and is
// needed only next to a DS3231, which owns 0x68. motionSetup() finds it.
// The INT pin from MPU6050 goes to PIN_MOTION_INT (D3/GPIO5).
//
// The accelerometer samples at MOTION_SAMPLE_HZ into the MPU's own FIFO; the
// ESP32 reads it in batches (every 250 ms while moving, every 4 s while
// still), so it can sleep in between. A still watch arms the MPU's motion
// interrupt, which wakes the ESP32 (light or deep sleep) when it moves again.
//
// Step detection (motion_algo.cpp): peaks of |a| above the gravity baseline,
// with an adaptive threshold, counted only in a steady rhythm (STEP_* in
// config.h), so typing and gestures don't add steps.
//
// Raise to wake: the gravity direction has to swing into the position the
// watch is read in and settle there (see RAISE_* in config.h). Any other
// movement (walking, typing) no longer lights the screen.

void motionSetup();
bool motionHealthy(); // fresh samples; INT wiring fault is reported separately
// True if the chip at addr answers WHO_AM_I like an MPU6050 (or a known
// MPU-6500-family part / clone). Tells it apart from a DS3231 at 0x68.
bool motionIsMpuAt(uint8_t addr);

// To be called in loop(). Returns true if a wrist raise just woke the display.
bool motionTick();
// One line of sensor state for the bench (serial 'm').
void motionPrintDiagnostics();

// Returns true if a violent shake was detected within the last SHAKE_MAX_AGE_MS
// (useful for gesture controls). The flag is always consumed, so a stale shake
// can never dismiss a later notification.
bool motionCheckForShake();

// Milliseconds since the last significant movement (Smart AOD: panel off when
// the watch lies still).
uint32_t motionGetIdleTimeMs();

// Reset the idle timers (button press, notification): the watch is in use.
void motionResetIdleTime();

// Milliseconds the watch has been lying completely still (not worn); drives
// deep sleep. 0 when there is no MPU, since nothing could wake us again.
uint32_t motionStillMs();

// A button was pressed, so the user is looking at the screen: learn the
// current orientation as the viewing position for raise to wake. Also keeps a
// raise-woken screen on when the wrist goes down (the watch is in use).
void motionLearnViewPose();

// Something else needs the screen (notification, call): don't let lowering
// the wrist put it to sleep.
void motionCancelWristDown();

// Tilt Maze: fresh accelerometer data without turning on the gyroscope.
// Axis mapping can be adjusted to the physical MPU mounting in config.h.
void motionSetGameMode(bool enabled);
bool motionGameSample(int16_t &x, int16_t &y);

// Viewing position (gravity direction × 1000 in sensor axes), for NVS.
bool motionGetViewPose(int16_t v[3]);   // false while nothing is learned yet
void motionSetViewPose(const int16_t v[3]);

// Before deep sleep: stop the FIFO, arm the motion interrupt as the wake
// source. Returns false if there is no MPU.
bool motionPrepareDeepSleep();

// Zero out stepsToday counter (e.g. at midnight, or STEPS_RESET BLE command).
// Saves new counter to NVS via the shared persist function.
void resetStepsToday();

// Returns true if the step-goal milestone was just crossed this tick. The
// caller should play a celebratory pulse.
bool stepGoalJustHit();

// Day the step count belongs to (month*100 + day, -1 = unknown). Set at boot
// from NVS; motionClockChanged() resets the count if the phone's clock says
// it's a new day.
int  motionDayTag();
void motionSetDayTag(int tag);
void motionClockChanged();

// ---- Debug / persistence helpers --------------------------------------------
// Force an artificial step for testing.
void motionInjectStep();
// Act out a wrist raise (bench testing over BLE, SIM|raise).
void motionSimulateRaise();

// Recorder for tuning (serial r / x / y): raw samples in RAM, dumped as CSV.
// Marks note button events (ButtonEvent values) and lost samples.
#define REC_MARK_GAP 99
void motionRecordStart();
void motionRecordStop();
void motionRecordDump();
void motionRecordMark(uint8_t event);
