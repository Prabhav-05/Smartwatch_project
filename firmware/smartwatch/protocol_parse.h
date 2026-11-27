#pragma once

// =============================================================================
// protocol_parse.h — pure (Arduino-free) helpers for the BLE text protocol
// =============================================================================
// Kept free of Arduino/NimBLE headers so the same code can be exercised by the
// host unit tests in firmware/test/.
//
// Phone → watch (write characteristic, UTF-8 text, "TAG|field|field..."):
//   NOTIF|app|text                       notification popup
//   TIME|utcEpochSec|tzOffsetSec         set the RTC (phone is the time source)
//   WX|tempC|icon|isDay|hiC|loC|hum|condition|place
//                                        weather (phone is the weather source)
//   MEDIA|artist|title|playing(0/1)      now playing
//   BATT|pct|charging(0/1)               phone battery (charging flag optional)
//   CONFIG|lat|lon|timeout|goal|vib|bright|dnd|dndStart|dndEnd|units|watchface|aod
//   CAM|state                            remote camera state (see CamState)
//   PHONE|ringing(0/1)                   find-my-phone state
//   CALL|1|caller|app  /  CALL|0         incoming call ringing / over
//   NAV|1|distance|instruction|eta  /  NAV|0
//                                        Google Maps directions (next turn)
//   AGENDA|count                         calendar: this many EVT| follow (0 = none)
//   EVT|i|start|end|allDay(0/1)|title|place
//                                        event i, times in local epoch seconds
//   FIND| / VIB|ms / FINDBADGE|          buzz the watch
//   STEPS_RESET                          zero today's steps
//   REQ|                                 phone asks for steps/watchface/battery
//   PWR|                                 power stats back (CMD_POWER_STATS)
//   SIM|raise  SIM|press|top  SIM|hold|bottom  SIM|steps|n
//                                        bench testing: act out a wearer
//   Anything else with a '|' is treated as a legacy "App|Message" notification.
//
// Watch → phone (notify characteristic, binary): see WatchCmd below.
// =============================================================================

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

// ---- Watch → phone command bytes --------------------------------------------
enum WatchCmd : uint8_t {
  CMD_PLAY_PAUSE   = 1,
  CMD_NEXT_TRACK   = 2,
  CMD_SHUTTER      = 3,
  CMD_OPEN_CAMERA  = 4,
  CMD_RING_PHONE   = 5,
  CMD_STOP_RING    = 6,
  CMD_DECLINE_CALL = 7,    // decline the ringing call (the phone fires its Decline action)
  CMD_PREV_TRACK   = 8,    // Mac media previous track
  CMD_BATTERY      = 100,  // [100, pct, charging]
  CMD_STEPS        = 101,  // [101, steps LE uint32]
  CMD_SYNC_REQUEST = 102,  // ask the phone for time + weather
  CMD_WATCHFACE    = 103,  // [103, style] — changed on the watch
  CMD_AGENDA_WINDOW = 106, // day, cursor uint16, identity/start uint32, fetch flag
  CMD_BRIGHTNESS = 105, // base, auto, pending, revision uint32
  CMD_POWER_STATS  = 104,  // reply to PWR| (bench testing), see bleSendPowerStats()
};

// ---- Remote camera states (phone → watch "CAM|n") ----------------------------
enum CamState : uint8_t {
  CAM_CLOSED    = 0,
  CAM_READY     = 1,
  CAM_SAVED     = 2,
  CAM_NEED_USER = 3,  // phone couldn't open the camera on its own
  CAM_BUSY      = 4,  // capturing
  CAM_UNKNOWN   = 255,
};

// ---- Weather icon ids (phone maps WMO weather codes onto these) -------------
enum WeatherIcon : uint8_t {
  WX_CLEAR   = 0,
  WX_PARTLY  = 1,
  WX_CLOUDY  = 2,
  WX_FOG     = 3,
  WX_DRIZZLE = 4,
  WX_RAIN    = 5,
  WX_SNOW    = 6,
  WX_THUNDER = 7,
  WX_ICON_COUNT
};

// ---- Generic field splitting -------------------------------------------------

// Tag = text before the first '|', or the whole string when there is none.
inline std::string messageTag(const std::string &raw) {
  size_t p = raw.find('|');
  return (p == std::string::npos) ? raw : raw.substr(0, p);
}

// Split everything after the tag into exactly `count` fields. Missing fields
// come back empty; the last field swallows any extra '|' characters so free
// text (a song title, a place name) can never shift the fields before it.
inline std::vector<std::string> splitFields(const std::string &raw, int count) {
  std::vector<std::string> out;
  out.reserve(count);
  size_t start = raw.find('|');
  if (start == std::string::npos) {
    out.assign(count, std::string());
    return out;
  }
  start++;
  while ((int)out.size() < count - 1) {
    size_t sep = raw.find('|', start);
    if (sep == std::string::npos) break;
    out.push_back(raw.substr(start, sep - start));
    start = sep + 1;
  }
  if ((int)out.size() < count && start <= raw.size())
    out.push_back(raw.substr(start));
  while ((int)out.size() < count)
    out.push_back(std::string());
  return out;
}

// Number of pipe-separated fields after the leading "CONFIG|" tag:
//   0 lat | 1 lon | 2 timeout | 3 stepGoal | 4 vib | 5 bright
//   6 dnd | 7 dndStart | 8 dndEnd | 9 units | 10 watchface | 11 aodMode
// Older app builds send 11 fields; the missing ones come back empty.
static const int CONFIG_FIELD_COUNT = 12;

// ---- Always-on display modes (CONFIG field 11) -------------------------------
enum AodMode : uint8_t {
  AOD_OFF    = 0,  // screen turns off when idle; raise wrist / press to wake
  AOD_SMART  = 1,  // AOD while worn; off at night (DND window) and when still
  AOD_ALWAYS = 2,  // AOD whenever idle (off only after a long still period)
  AOD_MODE_COUNT
};

inline std::vector<std::string> splitConfigPayload(const std::string &raw) {
  return splitFields(raw, CONFIG_FIELD_COUNT);
}

// Strict integer parse: the whole string must be a number.
inline bool parseLong(const std::string &s, long &out) {
  if (s.empty()) return false;
  char *end = nullptr;
  long v = strtol(s.c_str(), &end, 10);
  if (end == s.c_str() || *end != '\0') return false;
  out = v;
  return true;
}

inline bool parseLongLong(const std::string &s, long long &out) {
  if (s.empty()) return false;
  char *end = nullptr;
  long long v = strtoll(s.c_str(), &end, 10);
  if (end == s.c_str() || *end != '\0') return false;
  out = v;
  return true;
}

// "HH:MM" → minutes since midnight, or -1 if malformed.
inline int parseHHMM(const std::string &s) {
  size_t colon = s.find(':');
  if (colon == std::string::npos) return -1;
  long h = 0, m = 0;
  if (!parseLong(s.substr(0, colon), h) || !parseLong(s.substr(colon + 1), m)) return -1;
  if (h < 0 || h > 23 || m < 0 || m > 59) return -1;
  return (int)(h * 60 + m);
}

// Same rule as the app's DndWindow: inclusive, wraps past midnight.
inline bool minuteInWindow(int now, int start, int end) {
  if (start < 0 || end < 0) return false;
  return (start <= end) ? (now >= start && now <= end) : (now >= start || now <= end);
}

// ---- LiPo state of charge ------------------------------------------------------
// In-device LiPo voltage -> percent for a single-cell LiPo, linearly
// interpolated. This curve is intentionally tuned for the watch's "battery is
// powering a live board through a divider into the ADC" reading, not a lab
// resting-voltage measurement:
//   - 0% is nearer the actual brown-out / shutdown region, so the watch does
//     not sit at 0% for a long time while it still runs.
//   - 100% is reachable on-board at the end of charge, even if the measured
//     terminal voltage lands a little below an ideal unloaded 4.20 V.
// The middle stays flatter than a straight 3.3-4.2 V mapping, which would
// still read badly.
inline int lipoPercentFromMv(int mv) {
  static const int16_t MV[]  = {3100, 3450, 3550, 3630, 3680, 3720, 3750, 3770, 3790, 3810, 3830,
                                3850, 3870, 3900, 3940, 3980, 4020, 4060, 4090, 4120, 4140};
  static const int8_t  PCT[] = {0,    5,    10,   15,   20,   25,   30,   35,   40,   45,   50,
                                55,   60,   65,   70,   75,   80,   85,   90,   95,   100};
  const int n = (int)(sizeof(MV) / sizeof(MV[0]));
  if (mv <= MV[0]) return 0;
  if (mv >= MV[n - 1]) return 100;
  for (int i = 1; i < n; i++) {
    if (mv <= MV[i]) {
      return PCT[i - 1] + (int)((long)(mv - MV[i - 1]) * (PCT[i] - PCT[i - 1]) / (MV[i] - MV[i - 1]));
    }
  }
  return 100;
}

// ---- Step-goal clamp --------------------------------------------------------
// stepGoal is a uint16_t, so any value above 65535 silently wraps. Clamp the
// parsed CONFIG value before casting.
inline uint16_t clampStepGoal(unsigned long raw, unsigned long lo = 500) {
  if (raw < lo)
    return (uint16_t)lo;
  if (raw > 65535UL)
    return (uint16_t)65535;
  return (uint16_t)raw;
}

// ---- Weather -----------------------------------------------------------------
struct WeatherData {
  bool    valid    = false;
  int16_t tempC    = 0;
  int16_t hiC      = 0;
  int16_t loC      = 0;
  uint8_t humidity = 255;  // 255 = unknown
  uint8_t icon     = WX_CLOUDY;
  bool    isDay    = true;
  char    cond[24] = {0};
  char    place[24] = {0};
};

inline void copyField(char *dst, size_t dstSize, const std::string &src) {
  size_t n = src.size() < dstSize - 1 ? src.size() : dstSize - 1;
  memcpy(dst, src.data(), n);
  dst[n] = '\0';
  // Never leave half a UTF-8 sequence at the end of a truncated field.
  while (n > 0 && ((unsigned char)dst[n - 1] & 0xC0) == 0x80) n--;
  if (n > 0 && ((unsigned char)dst[n - 1] & 0xC0) == 0xC0) n--;
  if (src.size() > dstSize - 1) dst[n] = '\0';
}

// "WX|31|1|1|33|24|62|Partly cloudy|Hyderabad". Temperature is required;
// everything else falls back to a neutral value when missing or malformed.
inline bool parseWeatherPayload(const std::string &raw, WeatherData &out) {
  std::vector<std::string> f = splitFields(raw, 8);
  long t = 0;
  if (!parseLong(f[0], t) || t < -90 || t > 70) return false;

  WeatherData w;
  w.valid = true;
  w.tempC = (int16_t)t;
  long v = 0;
  w.icon  = (parseLong(f[1], v) && v >= 0 && v < WX_ICON_COUNT) ? (uint8_t)v : (uint8_t)WX_CLOUDY;
  w.isDay = !(parseLong(f[2], v) && v == 0);
  w.hiC   = (parseLong(f[3], v) && v >= -90 && v <= 70) ? (int16_t)v : w.tempC;
  w.loC   = (parseLong(f[4], v) && v >= -90 && v <= 70) ? (int16_t)v : w.tempC;
  w.humidity = (parseLong(f[5], v) && v >= 0 && v <= 100) ? (uint8_t)v : 255;
  copyField(w.cond, sizeof(w.cond), f[6]);
  copyField(w.place, sizeof(w.place), f[7]);
  out = w;
  return true;
}

// ---- Time --------------------------------------------------------------------
// "TIME|1760689000|19800" → local epoch (UTC + offset). Rejects anything before
// 2024 or a timezone offset outside ±14 h.
inline bool parseTimePayload(const std::string &raw, long long &localEpoch) {
  std::vector<std::string> f = splitFields(raw, 2);
  long long utc = 0;
  long long off = 0;
  if (!parseLongLong(f[0], utc) || utc < 1704067200LL || utc > 4102444800LL) return false;
  if (!f[1].empty() && !parseLongLong(f[1], off)) return false;
  if (off < -14 * 3600 || off > 14 * 3600) return false;
  localEpoch = utc + off;
  return true;
}

// ---- Shake freshness --------------------------------------------------------
// A shake is only actionable while it is fresh. Comparing this way also avoids
// millis() rollover issues.
inline bool shakeIsFresh(uint32_t nowMs, uint32_t detectedMs, uint32_t maxAgeMs) {
  return (uint32_t)(nowMs - detectedMs) <= maxAgeMs;
}

// ---- Midnight rollover ------------------------------------------------------
// Day tag is month*100 + day. Rollover is due when a previously-recorded tag
// differs from the current one (prevTag < 0 means "not initialized yet").
inline bool dayRolloverDue(int prevTag, int newTag) {
  return prevTag >= 0 && newTag != prevTag;
}

// ---- Navigation -------------------------------------------------------------
// The arrow for the next maneuver, read from Maps' instruction text ("Turn
// left onto MG Road", "At the roundabout, take the 2nd exit", "Make a U-turn").
enum NavTurn : uint8_t {
  TURN_STRAIGHT,
  TURN_SLIGHT_LEFT, TURN_LEFT, TURN_SHARP_LEFT,
  TURN_SLIGHT_RIGHT, TURN_RIGHT, TURN_SHARP_RIGHT,
  TURN_UTURN_LEFT, TURN_UTURN_RIGHT,
  TURN_ROUNDABOUT,
  TURN_ARRIVE,
};

inline bool textHas(const std::string &lower, const char *word) {
  return lower.find(std::string(" ") + word + " ") != std::string::npos;
}

inline NavTurn navTurnFromText(const std::string &text) {
  // Pad words so street names such as Brighton cannot become directions.
  std::string t(" ");
  for (unsigned char c : text) {
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 128) t += (char)c;
    else if (t.back() != ' ') t += ' ';
  }
  if (t.back() != ' ') t += ' ';
  // Ignore street names following a maneuver, including "onto Right Bank".
  for (const char *prefix : {" onto ", " toward ", " towards "}) {
    const size_t pos = t.find(prefix);
    if (pos != std::string::npos) t.resize(pos + 1);
  }
  const bool right = textHas(t, "right");
  const bool left = textHas(t, "left");
  if (textHas(t, "u turn") || textHas(t, "uturn"))
    return right ? TURN_UTURN_RIGHT : TURN_UTURN_LEFT;
  if (textHas(t, "roundabout") || textHas(t, "rotary") || textHas(t, "traffic circle"))
    return TURN_ROUNDABOUT;
  if (textHas(t, "arrive") || textHas(t, "destination")) return TURN_ARRIVE;
  if (!left && !right) return TURN_STRAIGHT;
  // "Turn left onto X Road towards Right Bank": the first side mentioned wins.
  const bool isRight = right && (!left || t.find(" right ") < t.find(" left "));
  if (textHas(t, "sharp")) return isRight ? TURN_SHARP_RIGHT : TURN_SHARP_LEFT;
  if (textHas(t, "slight") || textHas(t, "keep") || textHas(t, "bear") || textHas(t, "fork") ||
      textHas(t, "merge") || textHas(t, "exit") || textHas(t, "ramp"))
    return isRight ? TURN_SLIGHT_RIGHT : TURN_SLIGHT_LEFT;
  return isRight ? TURN_RIGHT : TURN_LEFT;
}
