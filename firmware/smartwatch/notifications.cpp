#include "notifications.h"
#include "clock.h"
#include "protocol_parse.h"

#include <Arduino.h>
#include <stdio.h>
#include <string.h>

// =============================================================================
// notifications.cpp — tiny ring buffer for the Alerts page
// =============================================================================

// RTC memory: zeroed at power-on, kept through deep sleep.
RTC_DATA_ATTR static NotifEntry entries[NOTIF_HISTORY_SIZE];
RTC_DATA_ATTR static uint8_t head = 0;    // index of the newest entry
RTC_DATA_ATTR static uint8_t count = 0;
RTC_DATA_ATTR static uint8_t unread = 0;

void notifPush(const char *app, const char *text) {
  head = (uint8_t)((head + NOTIF_HISTORY_SIZE - 1) % NOTIF_HISTORY_SIZE);
  NotifEntry &e = entries[head];
  copyField(e.app, sizeof(e.app), std::string(app ? app : ""));
  copyField(e.text, sizeof(e.text), std::string(text ? text : ""));
  e.rxTime = clockValid() ? clockEpochNow() : 0;  // 0 = arrived before the clock was set
  if (count < NOTIF_HISTORY_SIZE) count++;
  if (unread < NOTIF_HISTORY_SIZE) unread++;
}

uint8_t notifCount() { return count; }

const NotifEntry *notifGet(uint8_t idx) {
  if (idx >= count) return nullptr;
  return &entries[(head + idx) % NOTIF_HISTORY_SIZE];
}

uint8_t notifUnread() { return unread; }
void notifMarkAllRead() { unread = 0; }

void notifAgeText(const NotifEntry *e, char *out, uint8_t outSize) {
  if (!e || !e->rxTime) { if (outSize) out[0] = '\0'; return; }
  uint32_t now = clockEpochNow();
  uint32_t mins = now > e->rxTime ? (now - e->rxTime) / 60UL : 0;
  if (mins == 0)            snprintf(out, outSize, "now");
  else if (mins < 60)       snprintf(out, outSize, "%lum", (unsigned long)mins);
  else if (mins < 48 * 60)  snprintf(out, outSize, "%luh", (unsigned long)(mins / 60));
  else                      snprintf(out, outSize, "%lud", (unsigned long)(mins / 1440));
}
