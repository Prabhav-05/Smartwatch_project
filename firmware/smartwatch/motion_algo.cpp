#include "motion_algo.h"

// =============================================================================
// motion_algo.cpp — see motion_algo.h
// =============================================================================

#define BASELINE_ALPHA 30  // gravity baseline: per mille of each new sample (~1.3 s)

int32_t motionIsqrt(int32_t v) {
  if (v <= 0) return 0;
  int32_t x = v, y = (x + 1) / 2;
  while (y < x) { x = y; y = (x + v / x) / 2; }
  return x;
}

static int32_t absI(int32_t v) { return v < 0 ? -v : v; }

// ---- Steps ------------------------------------------------------------------------
// Every step jolts |a| above gravity and back. A peak counts when the smoothed
// deviation climbs over the threshold and then drops below -threshold/2. The
// threshold follows the recent step height (soft walking vs running), never
// below stepMinMg. Lone peaks — a gesture, typing, putting a cup down — are
// held back: only once stepConfirm peaks have come in a steady rhythm do they
// all count, and the rest of that walk counts live.

void StepDetector::reset() {
  inPeak_ = false;
  lastStepT_ = lastInterval_ = 0;
  run_ = pending_ = 0;
}

bool StepDetector::walking() const {
  return run_ >= p_.stepConfirm && lastStepT_ && now_ - lastStepT_ <= p_.stepMaxMs;
}

void StepDetector::candidate(uint32_t tp, int32_t height, uint32_t &out) {
  // The threshold follows real steps; a hard knock shouldn't lift it for long.
  const int32_t capped = height > 4 * p_.stepMinMg ? 4 * p_.stepMinMg : height;
  peakAvg_ = peakAvg_ ? (peakAvg_ * 3 + capped) / 4 : capped;

  if (!lastStepT_) {  // first peak ever
    lastStepT_ = tp;
    run_ = pending_ = 1;
    return;
  }
  const uint32_t dt = tp - lastStepT_;
  if (dt < p_.stepMinMs) return;  // the same step, ringing
  lastStepT_ = tp;

  const bool inRhythm =
      dt <= p_.stepMaxMs &&
      (!lastInterval_ ||
       (int32_t)absI((int32_t)dt - (int32_t)lastInterval_) * 100 <= p_.stepRhythmPct * (int32_t)lastInterval_);
  if (!inRhythm) {  // a new walk (or none) starts with this peak
    run_ = pending_ = 1;
    lastInterval_ = dt <= p_.stepMaxMs ? dt : 0;
    return;
  }
  lastInterval_ = dt;
  if (run_ >= p_.stepConfirm) {  // confirmed walk: count live
    out += 1;
    return;
  }
  run_++;
  pending_++;
  if (run_ >= p_.stepConfirm) {  // just confirmed: count the held-back steps too
    out += pending_;
    pending_ = 0;
  }
}

uint32_t StepDetector::feed(int32_t magMg, uint32_t t) {
  now_ = t;
  base_ = ((1000 - BASELINE_ALPHA) * base_ + BASELINE_ALPHA * magMg) / 1000;
  dev_ = magMg - base_;
  const int32_t s = (dev_ + d1_ + d2_) / 3;
  d2_ = d1_;
  d1_ = dev_;

  // Without steps the threshold relaxes back to the floor (~5 s).
  if (peakAvg_ > p_.stepMinMg) peakAvg_ -= (peakAvg_ - p_.stepMinMg) / 128 + 1;
  int32_t hi = peakAvg_ * p_.stepPeakFracPct / 100;
  if (hi < p_.stepMinMg) hi = p_.stepMinMg;

  uint32_t out = 0;
  if (!inPeak_) {
    if (s >= hi) {
      inPeak_ = true;
      peakVal_ = s;
      peakT_ = t;
    }
  } else {
    if (s > peakVal_) {
      peakVal_ = s;
      peakT_ = t;
    }
    if (s <= -hi / 2) {
      inPeak_ = false;
      candidate(peakT_, peakVal_, out);
    }
  }
  return out;
}

// ---- Raise to wake --------------------------------------------------------------
// The watch has to come from > ~50° away from the viewing position, reach it
// within raiseWindowMs, and hold steady there for the settle time.

int32_t RaiseDetector::cosToPose(int32_t x, int32_t y, int32_t z) const {
  const int32_t mag = motionIsqrt(x * x + y * y + z * z);
  if (mag < 300) return 0;  // free fall / garbage
  if (!learned_) return absI(z) * 100 / mag;  // either face up counts until a press teaches us
  const int64_t dot = (int64_t)x * pose_[0] + (int64_t)y * pose_[1] + (int64_t)z * pose_[2];
  return (int32_t)(dot * 100 / ((int64_t)mag * 1000));
}

int32_t RaiseDetector::viewCosPct() const { return cosToPose(gx_, gy_, gz_); }

RaiseDetector::Event RaiseDetector::feed(int32_t ax, int32_t ay, int32_t az, int32_t magMg,
                                         uint32_t t, bool walking) {
  if (!seeded_) {  // else settling from the guess would look like a raise (at boot)
    gx_ = fx_ = ax;
    gy_ = fy_ = ay;
    gz_ = fz_ = az;
    seeded_ = true;
  }
  gx_ += (ax - gx_) / 4;  // ~0.15 s time constant at 25 Hz
  gy_ += (ay - gy_) / 4;
  gz_ += (az - gz_) / 4;
  const int32_t c = viewCosPct();
  const bool steady = magMg > 750 && magMg < 1250;  // no big swing on top of gravity
  Event ev = NONE;

  if (c < p_.raiseAwayCosPct) lastAway_ = t;
  const uint32_t settle = walking ? p_.raiseSettleWalkMs : p_.raiseSettleMs;
  if (c >= p_.raiseViewCosPct && steady) {
    if (!viewSince_) viewSince_ = t ? t : 1;
    if (!fired_ && lastAway_ && t - viewSince_ >= settle && viewSince_ - lastAway_ <= p_.raiseWindowMs) {
      fired_ = true;
      ev = RAISE;
    }
  } else {
    viewSince_ = 0;                             // still swinging: the settle starts over
    if (c < p_.raiseViewCosPct) fired_ = false;  // left the position: the next raise counts
  }

  // Flick: looking at the screen (in the viewing position for a moment), a
  // quick roll well away and straight back. Slower than flickMaxMs is just
  // lowering the wrist.
  fx_ += (ax - fx_) / 2;
  fy_ += (ay - fy_) / 2;
  fz_ += (az - fz_) / 2;
  const int32_t cf = cosToPose(fx_, fy_, fz_);
  if (cf >= p_.raiseViewCosPct) {
    if (flickAwayAt_ && t - flickAwayAt_ <= p_.flickMaxMs && ev == NONE) ev = FLICK;
    flickAwayAt_ = 0;
    if (!lookSince_) lookSince_ = t ? t : 1;
  } else if (cf < p_.flickAwayCosPct) {
    if (!flickAwayAt_ && lookSince_ && t - lookSince_ >= 300) flickAwayAt_ = t ? t : 1;
    lookSince_ = 0;
    if (flickAwayAt_ && t - flickAwayAt_ > p_.flickMaxMs) flickAwayAt_ = 0;  // too slow
  }

  // Wrist down: well away from the viewing position for a moment.
  if (wristArmed_) {
    if (c < p_.wristDownCosPct) {
      if (!downSince_) downSince_ = t ? t : 1;
      if (t - downSince_ >= p_.wristDownMs) {
        wristArmed_ = false;
        downSince_ = 0;
        ev = WRIST_DOWN;
      }
    } else {
      downSince_ = 0;
    }
  }
  return ev;
}

bool RaiseDetector::learnPose() {
  const int32_t mag = motionIsqrt(gx_ * gx_ + gy_ * gy_ + gz_ * gz_);
  if (mag < 800 || mag > 1200) return false;  // moving: not a clean reading
  const int32_t n[3] = {gx_ * 1000 / mag, gy_ * 1000 / mag, gz_ * 1000 / mag};
  if (!learned_) {
    for (int i = 0; i < 3; i++) pose_[i] = (int16_t)n[i];
    learned_ = true;
    return true;
  }
  // Blend, then renormalise.
  int32_t v[3];
  for (int i = 0; i < 3; i++) v[i] = pose_[i] * 3 + n[i];
  const int32_t m = motionIsqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  if (m <= 0) return false;
  for (int i = 0; i < 3; i++) pose_[i] = (int16_t)(v[i] * 1000 / m);
  return true;
}

bool RaiseDetector::pose(int16_t v[3]) const {
  for (int i = 0; i < 3; i++) v[i] = pose_[i];
  return learned_;
}

bool RaiseDetector::setPose(const int16_t v[3]) {
  const int32_t m = motionIsqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  if (m < 900 || m > 1100) return false;
  for (int i = 0; i < 3; i++) pose_[i] = v[i];
  learned_ = true;
  return true;
}
