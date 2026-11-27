#pragma once
#include "protocol_parse.h"
#include "agenda_protocol.h"

namespace transport {
inline bool phoneCommand(const std::string &tag) {
  for (const char *known : {"NOTIF", "TIME", "WX", "MEDIA", "BATT", "CONFIG", "CAM", "PHONE",
                            "NAV", "AGENDA", "EVT", "CALL", "FIND", "VIB", "FINDBADGE",
                            "STEPS_RESET", "REQ", "PWR", "WEATHER", "ABEGIN", "AITEM", "AEND", "ASTATE", "BGET", "BRIGHT"})
    if (tag == known) return true;
  return false;
}
inline bool booleanField(const std::string &s) { return s == "0" || s == "1"; }
inline bool integerIn(const std::string &s, long low, long high) {
  long value;
  return parseLong(s, value) && value >= low && value <= high;
}
// Receipts describe applied controls, so reject malformed/no-op controls before
// the dispatcher runs. Legacy notifications retain their older permissive path.
inline bool receiptPayloadValid(const std::string &raw) {
  const std::string tag = messageTag(raw);
  if (tag == "ABEGIN" || tag == "AITEM" || tag == "AEND" || tag == "ASTATE") return calendar::shape(raw);
  if (tag == "BGET") return raw == "BGET" || raw == "BGET|";
  if (tag == "BRIGHT") {
    const auto f = splitFields(raw, 3); uint32_t revision;
    return calendar::number(f[0], revision) && integerIn(f[1], 0, 100) && booleanField(f[2]);
  }
  if (tag == "TIME") { long long epoch; return parseTimePayload(raw, epoch); }
  if (tag == "CALL" || tag == "PHONE" || tag == "NAV") {
    const auto fields = splitFields(raw, tag == "PHONE" ? 1 : tag == "CALL" ? 3 : 4);
    return booleanField(fields[0]);
  }
  if (tag == "CAM") return integerIn(splitFields(raw, 1)[0], 0, 255);
  if (tag == "AGENDA") return integerIn(splitFields(raw, 1)[0], 0, 3);
  if (tag == "EVT") {
    const auto f = splitFields(raw, 6);
    long long start, end;
    return integerIn(f[0], 0, 2) && parseLongLong(f[1], start) && parseLongLong(f[2], end) &&
           start >= 0 && end >= start && end <= UINT32_MAX && booleanField(f[3]);
  }
  if (tag == "CONFIG") {
    const auto f = splitConfigPayload(raw);
    long timeout;
    return parseLong(f[2], timeout) && integerIn(f[3], 1, 2147483647L) &&
           integerIn(f[4], 0, 100) && (f[5].empty() || integerIn(f[5], 0, 100)) && booleanField(f[6]) &&
           parseHHMM(f[7]) >= 0 && parseHHMM(f[8]) >= 0 && booleanField(f[9]) &&
           integerIn(f[10], 0, 3) && (f[11].empty() || integerIn(f[11], 0, 2));
  }
  if (tag == "STEPS_RESET" || tag == "REQ") return raw == tag || raw == tag + "|";
  return false;
}
}
