// =============================================================================
// motion_replay.cpp — run the watch's step and raise detectors on a PC
// =============================================================================
// Feeds recordings made with the watch's recorder (serial r / x / y, see
// docs/POWER.md) through the exact firmware code in motion_algo.cpp.
//
//   motion_replay [--name=value ...] [-v] rec.csv [rec2.csv ...]
//   motion_replay --selftest
//
// Parameters are MotionParams field names (--stepMinMg=150 --raiseSettleMs=200).
// Prints one line per file: steps, screen wakes from raises, wrist-down sleeps,
// flicks while the screen was on.
// The screen is modelled like the watch: a raise only wakes it when it's off
// or dim, a button mark wakes it and teaches the viewing position.
// =============================================================================

#include "../smartwatch/motion_algo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

struct Sample {
  int16_t ax, ay, az;
};

struct Recording {
  std::vector<Sample> samples;
  std::vector<std::pair<uint32_t, int>> marks;  // sample index, ButtonEvent (99 = gap)
  int16_t pose[3] = {0, 0, 1000};
  bool poseLearned = false;
};

static bool load(const char *path, Recording &r) {
  FILE *f = std::fopen(path, "r");
  if (!f) return false;
  char line[256];
  while (std::fgets(line, sizeof(line), f)) {
    unsigned idx, ev;
    int x, y, z, l;
    long t;
    if (std::sscanf(line, "# mark %u %u", &idx, &ev) == 2) {
      r.marks.push_back({idx, (int)ev});
    } else if (std::sscanf(line, "# pose %d %d %d %d", &x, &y, &z, &l) == 4) {
      r.pose[0] = (int16_t)x;
      r.pose[1] = (int16_t)y;
      r.pose[2] = (int16_t)z;
      r.poseLearned = l != 0;
    } else if (std::sscanf(line, "%ld,%d,%d,%d", &t, &x, &y, &z) == 4) {
      r.samples.push_back({(int16_t)x, (int16_t)y, (int16_t)z});
    }
  }
  std::fclose(f);
  return true;
}

struct Result {
  uint32_t steps = 0;
  uint32_t raises = 0;       // raises that woke the screen
  uint32_t wristDowns = 0;
  uint32_t flicks = 0;       // while the screen was on (they do nothing otherwise)
  std::vector<uint32_t> raiseTimes;
};

#define SCREEN_BRIGHT_MS (DEFAULT_DISPLAY_DIM_TIMEOUT_MS)
#define SCREEN_ON_MS     (DEFAULT_DISPLAY_DIM_TIMEOUT_MS + DISPLAY_AOD_AFTER_DIM_MS)

static Result run(const Recording &rec, const MotionParams &p, bool verbose) {
  StepDetector steps(p);
  RaiseDetector raise(p);
  if (rec.poseLearned) raise.setPose(rec.pose);
  Result res;
  const uint32_t sampleMs = 1000 / MOTION_SAMPLE_HZ;
  uint32_t screenOnAt = 0;
  bool screenOn = false;
  size_t mark = 0;
  for (uint32_t i = 0; i < rec.samples.size(); i++) {
    const uint32_t t = 1000 + i * sampleMs;  // never 0: the detectors use 0 as "unset"
    if (screenOn && t - screenOnAt >= SCREEN_ON_MS) screenOn = false;
    while (mark < rec.marks.size() && rec.marks[mark].first <= i) {
      const int ev = rec.marks[mark++].second;
      if (ev >= 1 && ev <= 5) {  // a button: the screen wakes, the pose is learned
        raise.learnPose();
        raise.armWristDown(false);
        screenOn = true;
        screenOnAt = t;
      }
    }
    const Sample &s = rec.samples[i];
    const int32_t mag = motionIsqrt(s.ax * s.ax + s.ay * s.ay + s.az * s.az);
    res.steps += steps.feed(mag, t);
    const RaiseDetector::Event ev = raise.feed(s.ax, s.ay, s.az, mag, t, steps.walking());
    if (ev == RaiseDetector::RAISE) {
      const bool dimOrOff = !screenOn || t - screenOnAt >= SCREEN_BRIGHT_MS;
      if (dimOrOff) {
        res.raises++;
        res.raiseTimes.push_back(t - 1000);
        screenOn = true;
        screenOnAt = t;
        raise.armWristDown(true);
        if (verbose) std::printf("  %7.2f s  raise -> screen on\n", (t - 1000) / 1000.0);
      }
    } else if (ev == RaiseDetector::WRIST_DOWN && screenOn) {
      res.wristDowns++;
      screenOn = false;
      if (verbose) std::printf("  %7.2f s  wrist down -> screen off\n", (t - 1000) / 1000.0);
    } else if (ev == RaiseDetector::FLICK && screenOn) {
      res.flicks++;
      if (verbose) std::printf("  %7.2f s  flick\n", (t - 1000) / 1000.0);
    }
    if (!screenOn && raise.wristDownArmed()) raise.armWristDown(false);
  }
  return res;
}

static bool setParam(MotionParams &p, const char *arg) {
  char name[48];
  long v;
  if (std::sscanf(arg, "--%47[^=]=%ld", name, &v) != 2) return false;
  const std::string n = name;
  if (n == "stepMinMg") p.stepMinMg = v;
  else if (n == "stepPeakFracPct") p.stepPeakFracPct = v;
  else if (n == "stepMinMs") p.stepMinMs = (uint32_t)v;
  else if (n == "stepMaxMs") p.stepMaxMs = (uint32_t)v;
  else if (n == "stepRhythmPct") p.stepRhythmPct = v;
  else if (n == "stepConfirm") p.stepConfirm = (uint8_t)v;
  else if (n == "raiseViewCosPct") p.raiseViewCosPct = v;
  else if (n == "raiseAwayCosPct") p.raiseAwayCosPct = v;
  else if (n == "raiseWindowMs") p.raiseWindowMs = (uint32_t)v;
  else if (n == "raiseSettleMs") p.raiseSettleMs = (uint32_t)v;
  else if (n == "raiseSettleWalkMs") p.raiseSettleWalkMs = (uint32_t)v;
  else if (n == "wristDownCosPct") p.wristDownCosPct = v;
  else if (n == "wristDownMs") p.wristDownMs = (uint32_t)v;
  else if (n == "flickAwayCosPct") p.flickAwayCosPct = v;
  else if (n == "flickMaxMs") p.flickMaxMs = (uint32_t)v;
  else return false;
  return true;
}

// ---- Self-test with synthetic signals ---------------------------------------------

static Recording synthetic(double seconds, void (*gen)(double t, double &x, double &y, double &z)) {
  Recording r;
  const int n = (int)(seconds * MOTION_SAMPLE_HZ);
  for (int i = 0; i < n; i++) {
    double x, y, z;
    gen(i / (double)MOTION_SAMPLE_HZ, x, y, z);
    r.samples.push_back({(int16_t)x, (int16_t)y, (int16_t)z});
  }
  return r;
}

static void genWalk(double t, double &x, double &y, double &z) {  // 2 steps/s, ±450 mg jolts
  x = 120 * std::sin(2 * M_PI * 1.0 * t);
  y = 0;
  z = 1000 + 450 * std::sin(2 * M_PI * 2.0 * t);
}

static void genTyping(double t, double &x, double &y, double &z) {  // irregular taps
  const double phase = std::fmod(t * 3.7 + std::sin(t * 1.3) * 2.1, 1.0);
  x = 0;
  y = 0;
  z = 1000 + (phase < 0.08 ? 350 : 0) + (std::fmod(t, 2.3) < 0.04 ? 300 : 0);
}

static void genRaise(double t, double &x, double &y, double &z) {  // arm down 2 s, look 3 s, x3
  const double c = std::fmod(t, 5.0);
  const double ang = c < 2.0 ? 90.0 : 0.0;  // degrees from screen-up
  x = 1000 * std::sin(ang * M_PI / 180);
  y = 0;
  z = 1000 * std::cos(ang * M_PI / 180);
}

// Looking at the screen (pressed a button at the start), one quick flick at
// 2 s, then the wrist slowly lowered at 4 s: one flick, not two.
static void genFlick(double t, double &x, double &y, double &z) {
  double ang = 0;
  if (t >= 2.0 && t < 2.25) ang = 100 * std::sin(M_PI * (t - 2.0) / 0.25);
  if (t >= 4.0) ang = std::min(90.0, (t - 4.0) / 1.5 * 90.0);
  x = 1000 * std::sin(ang * M_PI / 180);
  y = 0;
  z = 1000 * std::cos(ang * M_PI / 180);
}

static int selftest() {
  MotionParams p;
  int fails = 0;
  Result walk = run(synthetic(50, genWalk), p, false);
  std::printf("walk 50 s at 2 Hz: %u steps (expect ~100)\n", walk.steps);
  if (walk.steps < 95 || walk.steps > 101) fails++;
  Result typing = run(synthetic(120, genTyping), p, false);
  std::printf("typing 120 s: %u steps (expect 0)\n", typing.steps);
  if (typing.steps > 10) fails++;
  Result raise = run(synthetic(15, genRaise), p, false);
  std::printf("3 raises: %u wakes, %u wrist-downs (expect 3, 2-3)\n", raise.raises, raise.wristDowns);
  if (raise.raises != 3) fails++;
  Recording flickRec = synthetic(7, genFlick);
  flickRec.marks.push_back({0, 1});  // a button press: screen on, pose learned
  Result flick = run(flickRec, p, false);
  std::printf("1 flick + slow lowering: %u flicks (expect 1)\n", flick.flicks);
  if (flick.flicks != 1) fails++;
  std::printf(fails ? "SELFTEST FAILED\n" : "selftest ok\n");
  return fails ? 1 : 0;
}

int main(int argc, char **argv) {
  MotionParams p;
  bool verbose = false;
  std::vector<const char *> files;
  for (int i = 1; i < argc; i++) {
    if (!std::strcmp(argv[i], "--selftest")) return selftest();
    if (!std::strcmp(argv[i], "-v")) verbose = true;
    else if (argv[i][0] == '-' && argv[i][1] == '-') {
      if (!setParam(p, argv[i])) {
        std::fprintf(stderr, "unknown parameter %s\n", argv[i]);
        return 2;
      }
    } else {
      files.push_back(argv[i]);
    }
  }
  if (files.empty()) {
    std::fprintf(stderr, "usage: motion_replay [--param=value ...] [-v] rec.csv ... | --selftest\n");
    return 2;
  }
  for (const char *f : files) {
    Recording rec;
    if (!load(f, rec)) {
      std::fprintf(stderr, "can't read %s\n", f);
      return 2;
    }
    if (verbose) std::printf("%s\n", f);
    Result r = run(rec, p, verbose);
    std::printf("%s: samples=%zu seconds=%.1f steps=%u raises=%u wristdowns=%u flicks=%u\n", f,
                rec.samples.size(), rec.samples.size() / (double)MOTION_SAMPLE_HZ, r.steps, r.raises,
                r.wristDowns, r.flicks);
  }
  return 0;
}
