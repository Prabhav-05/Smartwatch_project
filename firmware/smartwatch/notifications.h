#pragma once
#include <stdint.h>
#include "config.h"

// =============================================================================
// notifications.h — last NOTIF_HISTORY_SIZE notifications (newest first)
// =============================================================================
// Kept in RTC memory, so the Alerts page survives deep sleep.

struct NotifEntry {
  char     app[32];
  char     text[200];
  uint32_t rxTime;  // clockEpochNow() when received
};

void notifPush(const char *app, const char *text);
uint8_t notifCount();
const NotifEntry *notifGet(uint8_t idx);  // 0 = newest, nullptr if out of range
uint8_t notifUnread();
void notifMarkAllRead();

// "now", "5m", "3h", "2d" since the entry arrived.
void notifAgeText(const NotifEntry *e, char *out, uint8_t outSize);
