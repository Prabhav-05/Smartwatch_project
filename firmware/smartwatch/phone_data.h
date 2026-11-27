#pragma once
#include <stdint.h>
#include "config.h"
#include "protocol_parse.h"
#include "agenda_store.h"

// =============================================================================
// phone_data.h — everything the phone pushes to the watch
// =============================================================================
// The phone is the source of truth for time, weather, media and the remote
// camera / find-my-phone state. All of this is written from loop() (the BLE
// task only queues raw messages), so no locking is needed.

// ---- Weather ----------------------------------------------------------------
// Kept in RTC memory, so it survives deep sleep.
extern WeatherData weather;
void weatherSet(const WeatherData &w);  // new WX| from the phone
void weatherRestore();                  // setup(): bring it back after deep sleep
bool weatherIsStale();
uint32_t weatherAgeMinutes();           // since the last WX| arrived

// ---- Media ------------------------------------------------------------------
extern char mediaArtist[64];
extern char mediaTitle[128];
extern bool mediaIsPlaying;
extern bool mediaKnown;           // false until the first MEDIA| arrives

// ---- Remote camera / find my phone -------------------------------------------
extern uint8_t  camState;         // CamState
extern uint32_t camStateMs;
extern bool     phoneRinging;
extern uint32_t phoneStateMs;

// ---- Navigation (NAV|, Google Maps) ----------------------------------------------
extern bool     navActive;
extern char     navDist[24];      // "250 m"
extern char     navText[96];      // "Turn left onto MG Road"
extern char     navEta[48];       // "12 min · 4 km · 10:42"
extern uint8_t  navTurn;          // NavTurn, read from navText
extern uint32_t navUpdatedMs;

extern calendar::Store agendaStore;

// ---- Calendar (AGENDA| / EVT|) ----------------------------------------------------
struct AgendaEvent {
  uint32_t start, end;            // local epoch seconds
  bool     allDay;
  char     title[48];
  char     place[32];
};
extern AgendaEvent agenda[AGENDA_MAX];  // in start order, as the phone sends them
extern uint8_t     agendaCount;
extern bool        agendaKnown;         // an AGENDA| arrived since boot

// ---- Incoming call (CALL|) ------------------------------------------------------
extern bool     callActive;       // ringing on the phone right now
extern char     callName[48];     // caller, as the phone shows it
extern char     callApp[24];      // "Phone", "WhatsApp", ...
extern uint32_t callStartMs;

// ---- Time ---------------------------------------------------------------------
// Set the watch clock from a phone-supplied local time (see clock.h).
// Returns true if the clock moved.
bool timeApplyFromPhone(long long localEpoch);
bool timeSyncedSinceBoot();
