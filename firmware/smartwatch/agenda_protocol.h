#pragma once
#include "agenda_store.h"
#include "protocol_parse.h"
#include <stdio.h>

namespace calendar {
inline bool number(const std::string &s, uint32_t &out) {
  long long v;
  if (!parseLongLong(s, v) || v < 0 || v > UINT32_MAX) return false;
  out = (uint32_t)v; return true;
}
inline bool shape(const std::string &raw) {
  const auto tag = messageTag(raw);
  int fields = tag == "ABEGIN" ? 10 : tag == "AITEM" ? 10 : tag == "AEND" ? 1 : tag == "ASTATE" ? 2 : 0;
  if (!fields) return false;
  auto f = splitFields(raw, fields);
  uint32_t v[10] = {};
  int numbers = tag == "AITEM" ? 6 : tag == "ABEGIN" ? 9 : fields;
  for (int i = 0; i < numbers; ++i) if (!number(f[i], v[i])) return false;
  long a, b;
  if (tag == "ABEGIN") return v[0] && v[1] < 2 && v[3] <= 65535 && v[4] <= 65535 && v[5] <= CAPACITY && v[6] <= v[4] &&
    v[8] > v[7] && v[8] - v[7] <= 172800 && parseLong(f[9], a) && a >= -86400 && a <= 86400;
  if (tag == "AITEM") return v[0] && v[1] < CAPACITY && v[3] > v[2] && v[4] < 2 &&
    parseLong(f[6], a) && a >= -86400 && a <= 86400 && parseLong(f[7], b) && b >= -86400 && b <= 86400;
  if (tag == "ASTATE") return v[0] < 2 && v[1] >= 1 && v[1] <= 2;
  return v[0] != 0;
}
// -1 unrecognized, 0 invalid/rejected, 1 applied. ACKs reflect actual staging/commit.
inline int apply(Store &store, const std::string &raw, uint32_t now) {
  const auto tag = messageTag(raw);
  if (tag != "ABEGIN" && tag != "AITEM" && tag != "AEND" && tag != "ASTATE") return -1;
  if (!shape(raw)) return 0;
  auto f = splitFields(raw, tag == "ABEGIN" || tag == "AITEM" ? 10 : tag == "ASTATE" ? 2 : 1);
  uint32_t v[10] = {};
  for (int i = 0; i < (tag == "ABEGIN" ? 9 : tag == "AITEM" ? 6 : tag == "ASTATE" ? 2 : 1); ++i) number(f[i], v[i]);
  long a = 0, b = 0;
  if (tag == "ABEGIN") { parseLong(f[9], a); return store.begin(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], a) ? 1 : 0; }
  if (tag == "AEND") return store.commit(v[0], now) ? 1 : 0;
  if (tag == "ASTATE") { store.failure(v[0], v[1]); return 1; }
  Event e; e.start = v[2]; e.end = v[3]; e.allDay = v[4]; e.identity = v[5];
  parseLong(f[6], a); parseLong(f[7], b); e.startOffset = a; e.endOffset = b;
  copyField(e.title, sizeof(e.title), f[8].empty() ? std::string("(no title)") : f[8]);
  copyField(e.place, sizeof(e.place), f[9]);
  return store.item(v[0], v[1], e) ? 1 : 0;
}
}
