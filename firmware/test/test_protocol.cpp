// =============================================================================
// test_protocol.cpp — host unit tests for the pure firmware logic
// =============================================================================
// Build & run:  make -C firmware/test test
//
// Covers:
//   - tag / field splitting (CONFIG off-by-one regression, free-text last field)
//   - WX| weather and TIME| parsing, including malformed input
//   - UTF-8 safe truncation
//   - stepGoal uint16_t clamp, shake freshness, midnight rollover
// No Arduino toolchain required.
// =============================================================================

#include "../smartwatch/protocol_parse.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static int g_failures = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
      ++g_failures;                                                            \
    }                                                                          \
  } while (0)

// The latitude field must come back clean — previously it was "|17.3850"
// (leading pipe), which made strtod fail and silently kept the old value.
static void test_config_roundtrip() {
  const std::string raw =
      "CONFIG|17.3850|78.4867|15000|10000|70|80|0|22:00|07:00|1|2";
  std::vector<std::string> f = splitConfigPayload(raw);

  CHECK(f.size() == (size_t)CONFIG_FIELD_COUNT);
  CHECK(f[0] == "17.3850");
  CHECK(f[1] == "78.4867");
  CHECK(f[2] == "15000");
  CHECK(f[3] == "10000");
  CHECK(f[4] == "70");
  CHECK(f[5] == "80");
  CHECK(f[6] == "0");
  CHECK(f[7] == "22:00");
  CHECK(f[8] == "07:00");
  CHECK(f[9] == "1");
  CHECK(f[10] == "2");
}

static void test_config_missing_fields() {
  std::vector<std::string> f = splitConfigPayload("CONFIG|12.9|77.6");
  CHECK(f.size() == (size_t)CONFIG_FIELD_COUNT);
  CHECK(f[0] == "12.9");
  CHECK(f[1] == "77.6");
  CHECK(f[2].empty());
  CHECK(f[10].empty());

  // A bare tag yields all-empty fields rather than reading out of bounds.
  std::vector<std::string> g = splitConfigPayload("CONFIG");
  CHECK(g.size() == (size_t)CONFIG_FIELD_COUNT);
  CHECK(g[0].empty());

  // Empty leading field is handled (e.g. missing latitude).
  std::vector<std::string> h = splitConfigPayload("CONFIG||78.5|15000");
  CHECK(h[0].empty());
  CHECK(h[1] == "78.5");
}

static void test_tags_and_fields() {
  CHECK(messageTag("NOTIF|WhatsApp|hi") == "NOTIF");
  CHECK(messageTag("STEPS_RESET") == "STEPS_RESET");
  CHECK(messageTag("") == "");

  // The last field keeps any extra pipes: a message text can contain '|'.
  std::vector<std::string> f = splitFields("NOTIF|Chat|a|b|c", 2);
  CHECK(f.size() == 2);
  CHECK(f[0] == "Chat");
  CHECK(f[1] == "a|b|c");

  std::vector<std::string> m = splitFields("MEDIA|Artist|Title", 3);
  CHECK(m[0] == "Artist");
  CHECK(m[1] == "Title");
  CHECK(m[2].empty());

  std::vector<std::string> e = splitFields("NOTIF|", 2);
  CHECK(e[0].empty() && e[1].empty());
}

static void test_parse_long() {
  long v = 0;
  CHECK(parseLong("42", v) && v == 42);
  CHECK(parseLong("-7", v) && v == -7);
  CHECK(!parseLong("", v));
  CHECK(!parseLong("12abc", v));   // trailing junk is rejected
  CHECK(!parseLong("abc", v));
}

static void test_weather() {
  WeatherData w;
  CHECK(parseWeatherPayload("WX|31|1|1|33|24|62|Partly cloudy|Hyderabad", w));
  CHECK(w.valid);
  CHECK(w.tempC == 31);
  CHECK(w.icon == WX_PARTLY);
  CHECK(w.isDay);
  CHECK(w.hiC == 33 && w.loC == 24);
  CHECK(w.humidity == 62);
  CHECK(std::strcmp(w.cond, "Partly cloudy") == 0);
  CHECK(std::strcmp(w.place, "Hyderabad") == 0);

  // Night, negative temperature, unknown icon/humidity fall back safely.
  WeatherData n;
  CHECK(parseWeatherPayload("WX|-3|99|0|x||200|Snow|", n));
  CHECK(n.tempC == -3);
  CHECK(n.icon == WX_CLOUDY);
  CHECK(!n.isDay);
  CHECK(n.hiC == -3 && n.loC == -3);
  CHECK(n.humidity == 255);
  CHECK(n.place[0] == '\0');

  // Temperature is required and range-checked; a bad payload leaves the
  // previous value untouched.
  WeatherData keep;
  keep.tempC = 20;
  CHECK(!parseWeatherPayload("WX|hot|1", keep));
  CHECK(!parseWeatherPayload("WX|500|1", keep));
  CHECK(!parseWeatherPayload("WX", keep));
  CHECK(keep.tempC == 20 && !keep.valid);
}

static void test_time() {
  long long local = 0;
  CHECK(parseTimePayload("TIME|1760689000|19800", local));
  CHECK(local == 1760689000LL + 19800);
  CHECK(parseTimePayload("TIME|1760689000|-18000", local));
  CHECK(local == 1760689000LL - 18000);
  CHECK(parseTimePayload("TIME|1760689000", local));   // offset optional
  CHECK(local == 1760689000LL);

  CHECK(!parseTimePayload("TIME|0|0", local));           // before 2024
  CHECK(!parseTimePayload("TIME|abc|0", local));
  CHECK(!parseTimePayload("TIME|1760689000|99999", local));  // > 14 h offset
  CHECK(!parseTimePayload("TIME", local));
}

static void test_copy_field_utf8() {
  char buf[6];
  copyField(buf, sizeof(buf), "hello world");
  CHECK(std::strcmp(buf, "hello") == 0);

  // "café!" — é is 2 bytes (C3 A9). Truncating at 4 bytes must not leave a
  // dangling lead byte.
  char small[5];
  copyField(small, sizeof(small), "caf\xC3\xA9!");
  CHECK(std::strcmp(small, "caf") == 0);

  char fits[16];
  copyField(fits, sizeof(fits), "caf\xC3\xA9");
  CHECK(std::strcmp(fits, "caf\xC3\xA9") == 0);  // untouched when it fits
}

static void test_config_aod_field() {
  // New app: 12 fields, the last is the AOD mode.
  std::vector<std::string> f = splitConfigPayload(
      "CONFIG|17.3|78.4|8000|8000|70|80|1|22:30|07:00|0|1|2");
  CHECK(f.size() == (size_t)CONFIG_FIELD_COUNT);
  CHECK(f[10] == "1");
  CHECK(f[11] == "2");
  // Older app: 11 fields → AOD field empty (firmware keeps its current mode).
  std::vector<std::string> g = splitConfigPayload(
      "CONFIG|17.3|78.4|8000|8000|70|80|0|22:00|07:00|0|3");
  CHECK(g[10] == "3");
  CHECK(g[11].empty());
}

static void test_hhmm_and_window() {
  CHECK(parseHHMM("22:30") == 22 * 60 + 30);
  CHECK(parseHHMM("7:05") == 7 * 60 + 5);
  CHECK(parseHHMM("00:00") == 0);
  CHECK(parseHHMM("24:00") == -1);
  CHECK(parseHHMM("12:60") == -1);
  CHECK(parseHHMM("1230") == -1);
  CHECK(parseHHMM("") == -1);

  const int s = 22 * 60, e = 7 * 60;  // overnight
  CHECK(minuteInWindow(23 * 60, s, e));
  CHECK(minuteInWindow(3 * 60, s, e));
  CHECK(!minuteInWindow(12 * 60, s, e));
  CHECK(minuteInWindow(10 * 60, 9 * 60, 11 * 60));  // daytime
  CHECK(!minuteInWindow(10 * 60, -1, e));            // unset window
}

static void test_lipo_curve() {
  CHECK(lipoPercentFromMv(4250) == 100);
  CHECK(lipoPercentFromMv(4140) == 100);
  CHECK(lipoPercentFromMv(3840) == 52);
  CHECK(lipoPercentFromMv(3100) == 0);
  CHECK(lipoPercentFromMv(3000) == 0);
  // Monotonic and inside 0..100 across the whole range.
  int prev = -1;
  for (int mv = 3000; mv <= 4300; mv += 5) {
    int p = lipoPercentFromMv(mv);
    CHECK(p >= 0 && p <= 100);
    CHECK(p >= prev);
    prev = p;
  }
  // The middle stays flatter than a straight 3.3-4.2 V line, but the endpoints
  // are tuned for the watch's loaded in-device measurement.
  CHECK(lipoPercentFromMv(3800) == 42);
}

static void test_step_goal_clamp() {
  CHECK(clampStepGoal(10000) == 10000);
  CHECK(clampStepGoal(65535) == 65535);
  CHECK(clampStepGoal(100000) == 65535);  // would wrap to 34464 without clamp
  CHECK(clampStepGoal(1) == 500);         // floor
  CHECK(clampStepGoal(0) == 500);
}

static void test_shake_freshness() {
  CHECK(shakeIsFresh(1000, 0, 1500));
  CHECK(shakeIsFresh(1500, 0, 1500));   // boundary is inclusive
  CHECK(!shakeIsFresh(1501, 0, 1500));  // stale shake must not count
  CHECK(!shakeIsFresh(60000, 0, 1500));
  // millis() rollover safety: 21 ms after a wrap is still fresh
  CHECK(shakeIsFresh(5, 0xFFFFFFF0UL, 1500));
}

static void test_midnight_rollover() {
  CHECK(!dayRolloverDue(-1, 925));   // not initialized yet
  CHECK(!dayRolloverDue(925, 925));  // same day
  CHECK(dayRolloverDue(925, 926));   // next day
  CHECK(dayRolloverDue(1231, 101));  // month/year boundary
}

// CALL|1|caller|app rings, CALL|0 ends; the app field may be missing.
static void test_call() {
  std::vector<std::string> f = splitFields("CALL|1|Mom|Phone", 3);
  CHECK(messageTag("CALL|1|Mom|Phone") == "CALL");
  CHECK(f[0] == "1" && f[1] == "Mom" && f[2] == "Phone");
  f = splitFields("CALL|1|Unknown/withheld", 3);
  CHECK(f[0] == "1" && f[1] == "Unknown/withheld" && f[2].empty());
  f = splitFields("CALL|0", 3);
  CHECK(f[0] == "0" && f[1].empty() && f[2].empty());
}

// Maps' instruction text → the arrow on the watch.
static void test_nav_turn() {
  CHECK(navTurnFromText("Turn left onto MG Road") == TURN_LEFT);
  CHECK(navTurnFromText("Turn right") == TURN_RIGHT);
  CHECK(navTurnFromText("Slight right toward NH 44") == TURN_SLIGHT_RIGHT);
  CHECK(navTurnFromText("Keep left at the fork") == TURN_SLIGHT_LEFT);
  CHECK(navTurnFromText("Sharp left onto 5th Cross") == TURN_SHARP_LEFT);
  CHECK(navTurnFromText("Make a U-turn") == TURN_UTURN_LEFT);
  CHECK(navTurnFromText("Make a U-turn to the right") == TURN_UTURN_RIGHT);
  CHECK(navTurnFromText("At the roundabout, take the 2nd exit") == TURN_ROUNDABOUT);
  CHECK(navTurnFromText("Your destination is on the left") == TURN_ARRIVE);
  CHECK(navTurnFromText("Head north on Ring Rd") == TURN_STRAIGHT);
  CHECK(navTurnFromText("Continue on Brighton Road") == TURN_STRAIGHT);
  CHECK(navTurnFromText("Continue onto Right Bank Road") == TURN_STRAIGHT);
  CHECK(navTurnFromText("Turn left onto Roundabout Drive") == TURN_LEFT);
  CHECK(navTurnFromText("Continue straight") == TURN_STRAIGHT);
  // The first side mentioned wins over a place name later in the text.
  CHECK(navTurnFromText("Turn left onto Right Bank Rd") == TURN_LEFT);
  CHECK(navTurnFromText("Take exit 12 on the right") == TURN_SLIGHT_RIGHT);
  std::vector<std::string> f = splitFields("NAV|1|250 m|Turn left|12 min", 4);
  CHECK(f[0] == "1" && f[1] == "250 m" && f[2] == "Turn left" && f[3] == "12 min");
}

int main() {
  test_nav_turn();
  test_call();
  test_config_roundtrip();
  test_config_missing_fields();
  test_tags_and_fields();
  test_parse_long();
  test_weather();
  test_time();
  test_copy_field_utf8();
  test_config_aod_field();
  test_hhmm_and_window();
  test_lipo_curve();
  test_step_goal_clamp();
  test_shake_freshness();
  test_midnight_rollover();

  if (g_failures == 0) {
    std::printf("All firmware logic tests passed.\n");
    return 0;
  }
  std::printf("%d check(s) FAILED.\n", g_failures);
  return 1;
}
