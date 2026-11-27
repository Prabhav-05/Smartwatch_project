#pragma once
#include <stdint.h>
#include "config.h"

// =============================================================================
// motion_algo.h — step counter and raise to wake, free of Arduino/ESP code
// =============================================================================
// Both are fed one accelerometer sample at a time (milli-g, and the sample's
// time in ms). motion.cpp runs them on the watch; firmware/test/motion_replay
// runs the very same code over recorded sessions to tune MotionParams on a PC.

struct MotionParams {
  // Steps: peaks of |a| above the gravity baseline, counted only in a rhythm.
  int32_t  stepMinMg        = STEP_MIN_MG;          // lowest peak that can be a step
  int32_t  stepPeakFracPct  = STEP_PEAK_FRAC_PCT;   // threshold: % of the recent peak height
  uint32_t stepMinMs        = STEP_MIN_MS;          // closer peaks are one step (bounce)
  uint32_t stepMaxMs        = STEP_MAX_MS;          // a longer gap ends the walk
  int32_t  stepRhythmPct    = STEP_RHYTHM_PCT;      // intervals within ±this % = in rhythm
  uint8_t  stepConfirm      = STEP_CONFIRM;         // steps in rhythm before any count
  // Raise to wake / wrist down
  int32_t  raiseViewCosPct  = RAISE_VIEW_COS_PCT;
  int32_t  raiseAwayCosPct  = RAISE_AWAY_COS_PCT;
  uint32_t raiseWindowMs    = RAISE_WINDOW_MS;
  uint32_t raiseSettleMs    = RAISE_SETTLE_MS;
  uint32_t raiseSettleWalkMs = RAISE_SETTLE_WALK_MS;
  int32_t  wristDownCosPct  = WRIST_DOWN_COS_PCT;
  uint32_t wristDownMs      = WRIST_DOWN_MS;
  int32_t  flickAwayCosPct  = FLICK_AWAY_COS_PCT;
  uint32_t flickMaxMs       = FLICK_MAX_MS;
};

int32_t motionIsqrt(int32_t v);

// Physical inactivity, independent of notifications or display/button wakeups.
class StillnessTracker {
 public:
  void feed(int32_t x, int32_t y, int32_t z, uint32_t now) {
    if (!seeded_) { seeded_ = true; anchorX_ = x; anchorY_ = y; anchorZ_ = z; lastMotion_ = now; return; }
    int64_t dx = x - anchorX_, dy = y - anchorY_, dz = z - anchorZ_;
    if (dx * dx + dy * dy + dz * dz >= 80 * 80) {
      if (++movingSamples_ >= 2) {
        lastMotion_ = now; anchorX_ = x; anchorY_ = y; anchorZ_ = z; movingSamples_ = 0;
      }
    } else movingSamples_ = 0;
  }
  uint32_t idleMs(uint32_t now) const { return now - lastMotion_; }
 private:
  bool seeded_ = false;
  uint8_t movingSamples_ = 0;
  int32_t anchorX_ = 0, anchorY_ = 0, anchorZ_ = 1000;
  uint32_t lastMotion_ = 0;
};

class StepDetector {
 public:
  explicit StepDetector(const MotionParams &p) : p_(p) {}
  // One sample of |a| in mg. Returns the steps to add now: 0, 1, or a whole
  // batch at once when a walk's first steps are confirmed.
  uint32_t feed(int32_t magMg, uint32_t t);
  int32_t deviation() const { return dev_; }   // |a| minus the gravity baseline
  bool walking() const;                        // inside a confirmed rhythm now
  void reset();

 private:
  void candidate(uint32_t tp, int32_t height, uint32_t &out);

  const MotionParams &p_;
  int32_t  base_ = 1000;      // running gravity estimate (mg)
  int32_t  dev_ = 0;
  int32_t  d1_ = 0, d2_ = 0;  // previous deviations (3-sample smoothing)
  int32_t  peakAvg_ = 0;      // recent step peak height, for the adaptive threshold
  bool     inPeak_ = false;
  int32_t  peakVal_ = 0;
  uint32_t peakT_ = 0;
  uint32_t lastStepT_ = 0;    // last accepted peak (0 = none yet)
  uint32_t lastInterval_ = 0;
  uint8_t  run_ = 0;          // peaks in the current rhythm
  uint8_t  pending_ = 0;      // of those, not counted yet
  uint32_t now_ = 0;
};

class RaiseDetector {
 public:
  enum Event : uint8_t { NONE, RAISE, WRIST_DOWN, FLICK };

  explicit RaiseDetector(const MotionParams &p) : p_(p) {}
  // One sample (mg). `walking` lengthens the settle time: an arm swing passes
  // through the viewing position too.
  Event feed(int32_t ax, int32_t ay, int32_t az, int32_t magMg, uint32_t t, bool walking);
  // The screen woke from a raise: report WRIST_DOWN once the wrist is lowered.
  void armWristDown(bool on) { wristArmed_ = on; downSince_ = 0; }
  bool wristDownArmed() const { return wristArmed_; }

  // Viewing position (unit vector ×1000), learned from button presses.
  bool learnPose();                     // false while moving (not a clean reading)
  bool pose(int16_t v[3]) const;        // false while nothing is learned yet
  bool setPose(const int16_t v[3]);     // false if it isn't a unit vector ×1000
  int32_t gx() const { return gx_; }
  int32_t gy() const { return gy_; }
  int32_t gz() const { return gz_; }
  int32_t viewCosPct() const;           // cos(angle to the viewing position) ×100

 private:
  int32_t cosToPose(int32_t x, int32_t y, int32_t z) const;

  const MotionParams &p_;
  int32_t  gx_ = 0, gy_ = 0, gz_ = 1000;  // fast low-pass of the raw vector
  bool     seeded_ = false;   // g starts at the first sample, not at a guess
  int16_t  pose_[3] = {0, 0, 1000};
  bool     learned_ = false;   // until then either face (±Z) counts
  uint32_t lastAway_ = 0;
  uint32_t viewSince_ = 0;
  bool     fired_ = false;     // already fired for this raise
  bool     wristArmed_ = false;
  uint32_t downSince_ = 0;
  int32_t  fx_ = 0, fy_ = 0, fz_ = 1000;  // lighter filter for flicks (they're quick)
  uint32_t lookSince_ = 0;    // fast vector in the viewing position since
  uint32_t flickAwayAt_ = 0;  // left it after a look: a flick if it's back soon
};
