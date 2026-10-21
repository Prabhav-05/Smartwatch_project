#include "motor.h"
#include "config.h"
#include "power.h"
#include <Arduino.h>
#include "driver/gpio.h"

// =============================================================================
// motor.cpp — LEDC PWM vibration motor with duty cycle intensity
// =============================================================================
// With MOTOR_ENABLED 0 (config.h: no motor fitted) every call below is a no-op
// and PIN_MOTOR is left alone, so callers needn't know.

static uint32_t motorStartMs  = 0;
static bool     motorActive   = false;
static uint32_t currentMotorDurationMs = MOTOR_PULSE_MS;
static uint8_t  currentDuty   = 0;

// ---- Multi-pulse pattern state (non-blocking) ------------------------------
static bool     patternActive     = false;
static uint8_t  patternPulsesLeft = 0;
static uint16_t patternOnMs       = 0;
static uint16_t patternOffMs      = 0;
static bool     patternInGap      = false;
static uint32_t patternPhaseStart = 0;

// Map vibration percentage 0..100 → LEDC duty 0..MOTOR_PWM_DUTY_MAX.
// Apply a soft curve so low percentages don't silently fail (tiny ERM motors
// need a minimum duty to start moving).
static uint8_t pctToDuty(uint8_t pct) {
    if (pct == 0) return 0;
    if (pct > 100) pct = 100;
    // Floor at 15% — typical minimum-starting duty for a 3V ERM on PWM
    uint8_t floored = (pct < 15) ? 15 : pct;
    uint32_t duty = ((uint32_t)floored * MOTOR_PWM_DUTY_MAX) / 100U;
    if (duty < 1) duty = 1;
    if (duty > MOTOR_PWM_DUTY_MAX) duty = MOTOR_PWM_DUTY_MAX;
    return (uint8_t)duty;
}

static void setDuty(uint8_t duty) {
    if (!MOTOR_ENABLED) return;
    currentDuty = duty;
#if defined(ESP32) || defined(ESP8266)
    ledcWrite(PIN_MOTOR, duty);
#else
    digitalWrite(PIN_MOTOR, (duty > 0) ? HIGH : LOW);
#endif
    // The PWM timer stops in light sleep (it could freeze the pin high), so
    // stay awake while the motor runs. Gaps between pulses may sleep.
    powerLock(PWR_LOCK_MOTOR, duty > 0);
}

void motorSetup() {
    if (!MOTOR_ENABLED) {
        Serial.println("[Motor] Disabled (MOTOR_ENABLED 0 in config.h)");
        return;
    }
#if defined(ESP32) || defined(ESP8266)
    // Deep sleep holds the pin low; release it before the PWM takes over.
    gpio_hold_dis((gpio_num_t)PIN_MOTOR);
    gpio_deep_sleep_hold_dis();
    // ESP32 Arduino-3.x ledc API: pin, freq, resolution bits
    ledcAttach(PIN_MOTOR, MOTOR_PWM_LEDC_FREQ, MOTOR_PWM_LEDC_RES);
    setDuty(0);
    // In light sleep every pin is isolated (floating). Pull this one down
    // instead, so the transistor's base can't drift and switch the motor on.
    gpio_sleep_set_direction((gpio_num_t)PIN_MOTOR, GPIO_MODE_INPUT);
    gpio_sleep_set_pull_mode((gpio_num_t)PIN_MOTOR, GPIO_PULLDOWN_ONLY);
    gpio_sleep_sel_en((gpio_num_t)PIN_MOTOR);
#else
    pinMode(PIN_MOTOR, OUTPUT);
    digitalWrite(PIN_MOTOR, LOW);
#endif
    Serial.printf("[Motor] PWM LEDC freq=%dHz res=%dbit pin=%d\n",
                  MOTOR_PWM_LEDC_FREQ, MOTOR_PWM_LEDC_RES, PIN_MOTOR);
}

void motorPulse() {
    motorVibrateDuration(MOTOR_PULSE_MS);
}

void motorVibrateDuration(uint32_t durationMs) {
    motorVibrateDuration(durationMs, vibrationPct);
}

void motorVibrateDuration(uint32_t durationMs, uint8_t overridePct) {
    if (!MOTOR_ENABLED) return;
    uint8_t duty = pctToDuty(overridePct);
    patternActive = false;   // a single pulse supersedes any running pattern
    if (duty == 0 || durationMs == 0) {
        setDuty(0);
        motorActive = false;
        return;
    }
    setDuty(duty);
    motorStartMs = millis();
    currentMotorDurationMs = durationMs;
    motorActive = true;
    powerWakeWithin(durationMs);  // started mid-loop: be back in time to stop it
    Serial.printf("[Motor] Vibrate %lu ms @%d%% (duty %d/%d)\n",
                  (unsigned long)durationMs, overridePct, duty, MOTOR_PWM_DUTY_MAX);
}

void motorStartPattern(uint8_t pulses, uint16_t onMs, uint16_t offMs) {
    if (!MOTOR_ENABLED || pulses == 0 || onMs == 0) return;
    motorActive       = false;   // pattern owns the output now
    patternPulsesLeft = pulses;
    patternOnMs       = onMs;
    patternOffMs      = offMs;
    patternInGap      = false;
    patternActive     = true;
    patternPhaseStart = millis();
    setDuty(pctToDuty(vibrationPct));
    powerWakeWithin(onMs);  // started mid-loop: be back in time for the first edge
    Serial.printf("[Motor] Pattern: %u pulses, %ums on / %ums off\n",
                  (unsigned)pulses, (unsigned)onMs, (unsigned)offMs);
}

void motorStop() {
    patternActive = false;
    motorActive   = false;
    setDuty(0);
}

bool motorBusy() { return motorActive || patternActive; }

void motorPrepareDeepSleep() {
    if (!MOTOR_ENABLED) return;
    motorStop();
#if defined(ESP32) || defined(ESP8266)
    ledcDetach(PIN_MOTOR);
    pinMode(PIN_MOTOR, OUTPUT);
    digitalWrite(PIN_MOTOR, LOW);
    gpio_hold_en((gpio_num_t)PIN_MOTOR);  // stays low while the chip is off
    gpio_deep_sleep_hold_en();
#endif
}

void tickMotor() {
    if (patternActive) {
        uint32_t elapsed = millis() - patternPhaseStart;
        if (!patternInGap) {
            if (elapsed >= patternOnMs) {
                setDuty(0);
                patternInGap = true;
                patternPhaseStart = millis();
            }
        } else if (elapsed >= patternOffMs) {
            if (patternPulsesLeft <= 1) {
                patternActive = false;
            } else {
                patternPulsesLeft--;
                setDuty(pctToDuty(vibrationPct));
                patternInGap = false;
                patternPhaseStart = millis();
            }
        }
        if (patternActive) {
            uint32_t phase = patternInGap ? patternOffMs : patternOnMs;
            uint32_t el = millis() - patternPhaseStart;
            powerWakeWithin(el >= phase ? 0 : phase - el);
        }
        return;
    }

    if (motorActive) {
        uint32_t elapsed = millis() - motorStartMs;
        if (elapsed >= currentMotorDurationMs) {
            setDuty(0);
            motorActive = false;
        } else {
            powerWakeWithin(currentMotorDurationMs - elapsed);
        }
    }
}

uint8_t motorCurrentDuty() { return currentDuty; }
