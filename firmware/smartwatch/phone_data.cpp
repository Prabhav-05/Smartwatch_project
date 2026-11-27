#include "phone_data.h"
#include "clock.h"
#include "config.h"

#include <Arduino.h>
#include <string.h>

// =============================================================================
// phone_data.cpp — cached phone data
// =============================================================================

WeatherData weather;
static uint32_t weatherRxTime = 0;  // clockEpochNow() when it arrived (0 = never)

// Deep sleep keeps only RTC memory. The weather is copied there as plain
// bytes, so nothing re-initialises it on the next boot.
#define RTC_WEATHER_MAGIC 0x57580001UL
RTC_DATA_ATTR static uint32_t rtcWeatherMagic = 0;
RTC_DATA_ATTR static uint32_t rtcWeatherTime = 0;
RTC_DATA_ATTR static uint8_t  rtcWeather[sizeof(WeatherData)];

char mediaArtist[64] = "";
char mediaTitle[128] = "";
bool mediaIsPlaying = false;
bool mediaKnown = false;

uint8_t  camState = CAM_UNKNOWN;
uint32_t camStateMs = 0;
bool     phoneRinging = false;
uint32_t phoneStateMs = 0;

bool     navActive = false;
char     navDist[24] = "";
char     navText[96] = "";
char     navEta[48] = "";
uint8_t  navTurn = 0;
uint32_t navUpdatedMs = 0;

calendar::Store agendaStore;
AgendaEvent agenda[AGENDA_MAX];
uint8_t     agendaCount = 0;
bool        agendaKnown = false;

bool     callActive = false;
char     callName[48] = "";
char     callApp[24] = "";
uint32_t callStartMs = 0;

static bool timeSynced = false;

void weatherSet(const WeatherData &w) {
  weather = w;
  weatherRxTime = clockEpochNow();
  memcpy(rtcWeather, &weather, sizeof(WeatherData));
  rtcWeatherTime = weatherRxTime;
  rtcWeatherMagic = RTC_WEATHER_MAGIC;
}

void weatherRestore() {
  if (rtcWeatherMagic != RTC_WEATHER_MAGIC) return;
  memcpy(&weather, rtcWeather, sizeof(WeatherData));
  weatherRxTime = rtcWeatherTime;
}

uint32_t weatherAgeMinutes() {
  uint32_t now = clockEpochNow();
  return (weatherRxTime && now > weatherRxTime) ? (now - weatherRxTime) / 60UL : 0;
}

bool weatherIsStale() {
  return weatherRxTime == 0 || weatherAgeMinutes() > WEATHER_STALE_MS / 60000UL;
}

bool timeSyncedSinceBoot() { return timeSynced; }

bool timeApplyFromPhone(long long localEpoch) {
  timeSynced = true;
  return clockSetLocal(localEpoch);
}
