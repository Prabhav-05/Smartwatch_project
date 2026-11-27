#pragma once
#include <stdint.h>

// =============================================================================
// timers.h — stopwatch, countdown timer and the move reminder
// =============================================================================
// All run on millis(), which keeps counting through light sleep. timersTick()
// fires the end-of-timer and "time to move" alerts (screenShowAlert) and asks
// the loop to wake up in time for them.

// ---- Stopwatch ------------------------------------------------------------------
void     stopwatchStartStop();
void     stopwatchReset();
bool     stopwatchRunning();
uint32_t stopwatchMs();

// ---- Countdown timer (length from the TIMER_PRESETS_MIN list in config.h) -------
enum TimerState : uint8_t { TIMER_IDLE, TIMER_RUNNING, TIMER_PAUSED };
void timersSetup();
void timersPersist(); // checkpoint as paused before intentional restart/sleep
TimerState timerState();
uint32_t   timerTotalMs();      // the chosen preset (idle) or the running timer's length
uint32_t   timerRemainingMs();
void       timerNextPreset();   // idle only
void       timerStartPause();   // start / pause / resume
void       timerCancel();

// Something is actively counting. A persisted paused timer permits deep sleep.
bool timersBusy();

// Every loop pass.
void timersTick();
