#pragma once
#include <stdint.h>
#include "config.h"

// =============================================================================
// motor.h — Non-blocking vibration motor driver (LEDC PWM-based)
// =============================================================================
// The vibration motor is driven by a 2N2222A transistor circuit:
//   ESP32 GPIO (PIN_MOTOR) → 1kΩ resistor → 2N2222A base
//   Collector → motor → VCC (3.3V or battery voltage)
//   1N4007 flyback diode across the motor terminals
//
// Intensity is applied using ESP32 LEDC PWM on MOTOR_PWM_LEDC_CH with
// MOTOR_PWM_LEDC_RES bit resolution — duty cycle = (vibrationPct / 100).
// PIN_MOTOR is defined in config.h.

void motorSetup();

// Fire a single non-blocking pulse for MOTOR_PULSE_MS duration, using the
// current vibrationPct global (0..100%) as duty cycle.
// Calling again while a pulse is active resets the timer.
void motorPulse();

// Non-blocking vibration for a specific duration, using the global
// vibrationPct duty cycle.
void motorVibrateDuration(uint32_t durationMs);

// Non-blocking vibration at a specific override intensity (0..100%).
void motorVibrateDuration(uint32_t durationMs, uint8_t overridePct);

// Non-blocking repeating pulse pattern: `pulses` bursts of `onMs`, each
// separated by an `offMs` gap. Driven entirely by tickMotor() — returns
// immediately, so it is safe to call from the BLE callback. Supersedes any
// active single pulse. Uses the current vibrationPct intensity.
void motorStartPattern(uint8_t pulses, uint16_t onMs, uint16_t offMs);

// Stop any active pattern/pulse immediately.
void motorStop();

// Call every loop() iteration — turns off motor when pulse duration expires,
// and asks loop() to come back in time for the next on/off edge.
void tickMotor();

// A pulse or pattern is running.
bool motorBusy();

// Before deep sleep: stop, and hold the pin low while the chip is off.
void motorPrepareDeepSleep();

// Current duty being applied (0..MOTOR_PWM_DUTY_MAX); 0 = off.
uint8_t motorCurrentDuty();
