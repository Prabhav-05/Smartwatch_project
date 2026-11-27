#include "timers.h"
#include "clock.h"
#include "config.h"
#include "motion.h"
#include "power.h"
#include "screen.h"

#include <Arduino.h>
#ifndef GAME_PREVIEW
#include <Preferences.h>
#endif

// =============================================================================
// timers.cpp — see timers.h
// =============================================================================

// ---- Stopwatch ------------------------------------------------------------------

static bool     swRunning = false;
static uint32_t swStartMs = 0;  // millis() at the last start
static uint32_t swBankMs = 0;   // time counted before the last start

void stopwatchStartStop() {
  if (swRunning) {
    swBankMs += millis() - swStartMs;
    swRunning = false;
  } else {
    swStartMs = millis();
    swRunning = true;
  }
}

void stopwatchReset() {
  swRunning = false;
  swBankMs = 0;
}

bool stopwatchRunning() { return swRunning; }

uint32_t stopwatchMs() { return swBankMs + (swRunning ? millis() - swStartMs : 0); }

// ---- Countdown timer ------------------------------------------------------------

static const uint16_t PRESETS_MIN[] = TIMER_PRESETS_MIN;
static const uint8_t  PRESET_COUNT = sizeof(PRESETS_MIN) / sizeof(PRESETS_MIN[0]);

static uint8_t    preset = TIMER_DEFAULT_PRESET;
static TimerState tState = TIMER_IDLE;
static uint32_t   tTotalMs = 0;
static uint32_t   tEndMs = 0;   // running: when it ends
static uint32_t   tLeftMs = 0;  // paused: what was left

void timersSetup() {
#ifndef GAME_PREVIEW
  Preferences prefs;
  if (!prefs.begin("timers_v1", true)) return;
  const uint32_t total = prefs.getULong("total", 0);
  const uint32_t left = prefs.getULong("left", 0);
  preset = prefs.getUChar("preset", TIMER_DEFAULT_PRESET) % PRESET_COUNT;
  prefs.end();
  if (total > 0 && total <= 3600000UL && left > 0 && left <= total) {
    tTotalMs = total; tLeftMs = left; tState = TIMER_PAUSED;
  }
#endif
}
void timersPersist() {
#ifndef GAME_PREVIEW
  Preferences prefs;
  if (!prefs.begin("timers_v1", false)) { Serial.println("[Timer] Cannot save timer"); return; }
  const uint32_t left = tState == TIMER_IDLE ? 0 : timerRemainingMs();
  prefs.putULong("total", tTotalMs);
  prefs.putULong("left", left);
  prefs.putUChar("preset", preset);
  prefs.end();
#endif
}

TimerState timerState() { return tState; }

uint32_t timerTotalMs() {
  return tState == TIMER_IDLE ? PRESETS_MIN[preset] * 60000UL : tTotalMs;
}

uint32_t timerRemainingMs() {
  if (tState == TIMER_RUNNING) {
    const int32_t left = (int32_t)(tEndMs - millis());
    return left > 0 ? (uint32_t)left : 0;
  }
  if (tState == TIMER_PAUSED) return tLeftMs;
  return timerTotalMs();
}

void timerNextPreset() {
  if (tState == TIMER_IDLE) { preset = (uint8_t)((preset + 1) % PRESET_COUNT); timersPersist(); }
}

void timerStartPause() {
  switch (tState) {
    case TIMER_IDLE:
      tTotalMs = PRESETS_MIN[preset] * 60000UL;
      tEndMs = millis() + tTotalMs;
      tState = TIMER_RUNNING;
      break;
    case TIMER_RUNNING:
      tLeftMs = timerRemainingMs();
      tState = TIMER_PAUSED;
      break;
    case TIMER_PAUSED:
      tEndMs = millis() + tLeftMs;
      tState = TIMER_RUNNING;
      break;
  }
  timersPersist();
  powerWakeWithin(0);
}

void timerCancel() { tState = TIMER_IDLE; timersPersist(); }

bool timersBusy() { return swRunning || tState == TIMER_RUNNING; }

// ---- Move reminder --------------------------------------------------------------
// MOVE_ACTIVE_STEPS steps count as "moved"; MOVE_REMINDER_MS without that, while
// the watch is worn, in the day and outside the DND window, brings up the alert.

static uint32_t lastActiveMs = 0;
static uint32_t stepsAtMark = 0;
static uint32_t lastMoveCheckMs = 0;

static void moveReminderTick(uint32_t now) {
  if (lastMoveCheckMs && now - lastMoveCheckMs < 60000UL) return;
  lastMoveCheckMs = now ? now : 1;
  if (!lastActiveMs) lastActiveMs = now;
  if (stepsToday < stepsAtMark) stepsAtMark = stepsToday;  // new day
  if (stepsToday - stepsAtMark >= MOVE_ACTIVE_STEPS) {
    lastActiveMs = now;
    stepsAtMark = stepsToday;
    return;
  }
  if (now - lastActiveMs < MOVE_REMINDER_MS) return;
  if (!clockValid() || clockInDndWindow()) return;
  const int hour = clockNow().hour();
  if (hour < MOVE_HOURS_FROM || hour >= MOVE_HOURS_TO) return;
  if (motionStillMs() >= 10UL * 60UL * 1000UL) return;  // on a table, not on a wrist
  lastActiveMs = now;  // the next one comes MOVE_REMINDER_MS later at the earliest
  stepsAtMark = stepsToday;
  Serial.println("[Move] Time to move");
  screenShowAlert(ALERT_MOVE, "Time to move", "a short walk?");
}

void timersTick() {
  const uint32_t now = millis();
  if (tState == TIMER_RUNNING) {
    const int32_t left = (int32_t)(tEndMs - now);
    if (left <= 0) {
      tState = TIMER_IDLE;
      timersPersist();
      char sub[24];
      snprintf(sub, sizeof(sub), "%lu min timer", (unsigned long)(tTotalMs / 60000UL));
      Serial.printf("[Timer] Done (%s)\n", sub);
      screenShowAlert(ALERT_TIMER, "Time's up", sub);
    } else {
      powerWakeWithin((uint32_t)left);
    }
  }
  if (MOVE_REMINDER_ENABLED) moveReminderTick(now);
}
