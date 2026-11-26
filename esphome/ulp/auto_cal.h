#pragma once
#include <stdint.h>
#include "phase_tracker.h"

// Automatic magnetic recalibration on the ULP (host-tested in
// tests/ulp_auto_cal_test.cpp). Units are raw MMC5983MA codes: 163.84 per
// microtesla; at ~100 samples/s.
//
// TRACKING: the active calibration counts. Each sample must lie inside the
// calibration's 3-D box (every axis within its loop range plus a tolerance),
// so a sensor that has been moved, rotated or lifted off the meter stops
// counting. A run of samples outside the box (off_score) is a disturbance:
// the count is rolled back to where the field was last steadily inside the
// box, undoing anything counted while the sensor was being handled, and the
// ULP starts LEARNING.
//
// LEARNING: per-axis min/max boxes grow from the field, and a candidate
// tracker for each axis pair (XY, YZ, XZ) counts with the box's center and
// half-range. Turns counted while a box is still growing are not trusted: each
// growth restarts that candidate's credited turns and its phase coverage. A
// candidate is ready once it has covered READY_BINS of 16 phase bins and
// counted READY_TURNS since its box last grew, with few rejected samples. The
// main CPU then promotes it (or keeps the old calibration, if that counted the
// same turns), crediting the turns the candidate already counted. The old
// calibration keeps tracking during LEARNING in case the sensor went back to
// the same place, but its counts are provisional and the forward high-water
// mark does not move.
//
// The boxes restart ("re-arm") when the field has been still for
// STILL_SAMPLES (the sensor has been put down; the next flow learns from a
// clean box) and after REARM_SAMPLES of learning without a ready candidate
// (e.g. a box widened by handling).
#define ULP_AC_TRACKING 0u
#define ULP_AC_LEARNING 1u

#define ULP_AC_TOL_ABS 492          // 3 uT added to every axis's range
#define ULP_AC_OFF_STEP 2           // off_score per outside sample; -1 per inside
#define ULP_AC_OFF_TRIGGER 300      // ~1.5 s fully outside
#define ULP_AC_STILL_TOL 328        // 2 uT
#define ULP_AC_STILL_SAMPLES 6000   // ~60 s
#define ULP_AC_REARM_SAMPLES 3000   // ~30 s
#define ULP_AC_GROW_FLOOR 82        // 0.5 uT
#define ULP_AC_MIN_RADIUS 164       // 1 uT, as for a manual calibration
#define ULP_AC_READY_BINS 14
#define ULP_AC_READY_TURNS (2LL * 65536)
#define ULP_AC_READY_SAMPLES 100

typedef struct {
  UlpPhaseTracker t;
  int64_t base_q16;         // candidate turns at its box's last growth
  int64_t active_base_q16;  // active tracker turns at the same moment
  uint32_t coverage;        // phase bins (of 16) seen since then
  uint32_t samples, rejects;
} UlpCandidate;

typedef struct {
  uint32_t mode;
  // Active calibration's accepted region, set by the main CPU.
  uint32_t box_valid;
  int32_t box_lo[3], box_hi[3];
  uint32_t off_score;
  int64_t safe_turns_q16, safe_forward_q16;
  uint32_t disturbances;  // increments on each detected disturbance
  uint32_t settles;       // increments each time the field settles while learning
  // Learning.
  int32_t still_ref[3];
  uint32_t still_count;
  uint32_t armed, since_arm;
  int32_t lo[3], hi[3], grow[3];
  int64_t learn_start_q16;  // active tracker turns when learning began
  UlpCandidate cand[3];
  uint32_t ready_mask;
} UlpAutoCal;

// Axis pairs of the candidates.
static inline int ulp_ac_pair_a(int p) { return p == 1 ? 1 : 0; }
static inline int ulp_ac_pair_b(int p) { return p == 0 ? 1 : 2; }

static inline uint32_t ulp_ac_bits(uint32_t m) {
  uint32_t n = 0;
  for (; m; m &= m - 1) ++n;
  return n;
}

// Main CPU: the region the active calibration accepts. Centers and radii in
// raw codes for all three axes.
static inline void ulp_ac_set_box(UlpAutoCal *ac, const int32_t center[3], const int32_t radius[3]) {
  for (int i = 0; i < 3; ++i) {
    const int32_t r = radius[i] < 0 ? 0 : radius[i];
    const int32_t margin = r + r / 4 + ULP_AC_TOL_ABS;
    ac->box_lo[i] = center[i] - margin;
    ac->box_hi[i] = center[i] + margin;
  }
  ac->box_valid = 1;
}

// Main CPU: count with the active calibration from `turns`/`forward`.
static inline void ulp_ac_begin_tracking(UlpAutoCal *ac, int64_t turns, int64_t forward) {
  ac->mode = ULP_AC_TRACKING;
  ac->off_score = 0;
  ac->safe_turns_q16 = turns;
  ac->safe_forward_q16 = forward;
}

static inline void ulp_ac_begin_learning(UlpAutoCal *ac, int64_t active_turns) {
  ac->mode = ULP_AC_LEARNING;
  ac->armed = 0;
  ac->still_count = 0;
  ac->ready_mask = 0;
  ac->off_score = 0;
  ac->learn_start_q16 = active_turns;
}

static inline void ulp_ac_arm(UlpAutoCal *ac, const int32_t raw[3], int64_t active_turns) {
  for (int i = 0; i < 3; ++i) { ac->lo[i] = ac->hi[i] = raw[i]; ac->grow[i] = 0; }
  for (int p = 0; p < 3; ++p) {
    UlpCandidate *c = &ac->cand[p];
    c->t.center_a = c->t.center_b = 0;
    c->t.radius_a = c->t.radius_b = 0;
    c->t.phase = 0;
    c->t.turns_q16 = 0;
    c->t.phase_valid = 0;
    c->t.rejected = 0;
    c->base_q16 = 0;
    c->active_base_q16 = active_turns;
    c->coverage = c->samples = c->rejects = 0;
  }
  ac->armed = 1;
  ac->since_arm = 0;
  ac->ready_mask = 0;
}

static inline int ulp_ac_in_box(const UlpAutoCal *ac, const int32_t raw[3]) {
  for (int i = 0; i < 3; ++i)
    if (raw[i] < ac->box_lo[i] || raw[i] > ac->box_hi[i]) return 0;
  return 1;
}

static inline void ulp_ac_learn(UlpAutoCal *ac, const int32_t raw[3], int64_t active_turns) {
  int moved = !ac->armed;
  for (int i = 0; i < 3; ++i)
    if (ulp_abs32(raw[i] - ac->still_ref[i]) > ULP_AC_STILL_TOL) moved = 1;
  if (moved) {
    for (int i = 0; i < 3; ++i) ac->still_ref[i] = raw[i];
    ac->still_count = 0;
  } else if (ac->still_count < 0xFFFFFFFFu) {
    ++ac->still_count;
  }
  int rearm = !ac->armed;
  if (ac->still_count == ULP_AC_STILL_SAMPLES) {
    ++ac->settles;
    if (!ac->ready_mask) rearm = 1;
  }
  if (!ac->ready_mask && ac->since_arm >= ULP_AC_REARM_SAMPLES && ac->still_count < ULP_AC_STILL_SAMPLES) rearm = 1;
  if (rearm) {
    ulp_ac_arm(ac, raw, active_turns);
  } else if (ac->since_arm < 0xFFFFFFFFu) {
    ++ac->since_arm;
  }

  uint32_t grew = 0;
  for (int i = 0; i < 3; ++i) {
    int32_t ext = 0;
    if (raw[i] < ac->lo[i]) { ext = ac->lo[i] - raw[i]; ac->lo[i] = raw[i]; }
    else if (raw[i] > ac->hi[i]) { ext = raw[i] - ac->hi[i]; ac->hi[i] = raw[i]; }
    if (!ext) continue;
    ac->grow[i] += ext;
    int32_t threshold = (ac->hi[i] - ac->lo[i]) / 16;
    if (threshold < ULP_AC_GROW_FLOOR) threshold = ULP_AC_GROW_FLOOR;
    if (ac->grow[i] > threshold) { grew |= 1u << i; ac->grow[i] = 0; }
  }

  uint32_t ready = 0;
  for (int p = 0; p < 3; ++p) {
    UlpCandidate *c = &ac->cand[p];
    const int a = ulp_ac_pair_a(p), b = ulp_ac_pair_b(p);
    if (grew & ((1u << a) | (1u << b))) {
      c->base_q16 = c->t.turns_q16;
      c->active_base_q16 = active_turns;
      c->coverage = c->samples = c->rejects = 0;
    }
    const int32_t ra = (ac->hi[a] - ac->lo[a]) / 2, rb = (ac->hi[b] - ac->lo[b]) / 2;
    if (ra < ULP_AC_MIN_RADIUS || rb < ULP_AC_MIN_RADIUS) { c->t.phase_valid = 0; continue; }
    c->t.center_a = ac->lo[a] + ra;
    c->t.center_b = ac->lo[b] + rb;
    c->t.radius_a = ra;
    c->t.radius_b = rb;
    ++c->samples;
    if (ulp_track_sample(&c->t, raw[a], raw[b])) c->coverage |= 1u << ((uint32_t)c->t.phase >> 12);
    else ++c->rejects;
    int64_t credited = c->t.turns_q16 - c->base_q16;
    if (credited < 0) credited = -credited;
    if (ulp_ac_bits(c->coverage) >= ULP_AC_READY_BINS && credited >= ULP_AC_READY_TURNS &&
        c->samples >= ULP_AC_READY_SAMPLES && c->rejects * 8 <= c->samples)
      ready |= 1u << p;
  }
  ac->ready_mask = ready;
}

// One magnetometer sample. `active` counts when active_valid (a calibration
// is loaded); the forward high-water mark moves only while TRACKING.
static inline void ulp_ac_step(UlpAutoCal *ac, UlpPhaseTracker *active, int active_valid, int axis_a, int axis_b,
                               int32_t direction, int64_t *forward_high, const int32_t raw[3]) {
  if (ac->mode == ULP_AC_TRACKING) {
    if (!active_valid) return;
    if (ac->box_valid && !ulp_ac_in_box(ac, raw)) {
      active->phase_valid = 0;
      ++active->rejected;
      ac->off_score += ULP_AC_OFF_STEP;
      if (ac->off_score >= ULP_AC_OFF_TRIGGER) {
        active->turns_q16 = ac->safe_turns_q16;
        *forward_high = ac->safe_forward_q16;
        ++ac->disturbances;
        ulp_ac_begin_learning(ac, active->turns_q16);
      }
      return;
    }
    ulp_track_sample(active, raw[axis_a], raw[axis_b]);
    if (direction == 1 || direction == -1) {
      const int64_t forward = active->turns_q16 * direction;
      if (forward > *forward_high) *forward_high = forward;
    }
    if (ac->off_score) --ac->off_score;
    if (!ac->off_score) { ac->safe_turns_q16 = active->turns_q16; ac->safe_forward_q16 = *forward_high; }
    return;
  }
  if (active_valid) {
    if (!ac->box_valid || ulp_ac_in_box(ac, raw)) {
      // Provisional: rejections here are not reported as tracking rejections.
      const uint32_t rejected = active->rejected;
      ulp_track_sample(active, raw[axis_a], raw[axis_b]);
      active->rejected = rejected;
    } else {
      active->phase_valid = 0;
    }
  }
  ulp_ac_learn(ac, raw, active_valid ? active->turns_q16 : 0);
}
