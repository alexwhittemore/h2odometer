#pragma once
#include <stdint.h>

// Fixed-point phase tracker for the ESP32-S3 ULP. One turn is 65536 units.
// All divisions are 32-bit (the ULP has no 64-bit divide; libgcc's would cost
// ~2 KB of its memory). Ranges: raw codes and centers are 0..262144, so
// (raw - center) * 4096 fits in 31 bits; normalized x, y are clamped to
// +/-10240 before squaring.
typedef struct {
  int32_t center_a, center_b, radius_a, radius_b;
  int32_t phase;
  // Bridging (ulp_track_gap): consecutive unusable samples since the last good
  // one, and the size of the last accepted step (q16 per sample), which says
  // how far the disc could have turned during a gap. Both fit in what was
  // padding before turns_q16, so the struct size is unchanged.
  uint16_t reject_run, last_step;
  int64_t turns_q16;
  uint32_t phase_valid, rejected;
} UlpPhaseTracker;

// A rejected or missed sample keeps the last good phase, and the next good
// sample is measured from it, so rotation during a short run of bad samples
// is still counted (a weak spot in the disc's field at slow flow used to drop
// the rotation across it). The run may last longer while the disc was slow:
// the bridged step must stay under a quarter turn, and a disc that could have
// turned 3/4 turn during the gap would alias. Beyond the limit, the next good
// sample starts afresh, as every rejection did before.
#define ULP_BRIDGE_SLOW_STEP 328u     // under ~0.5 turn/s at 100 samples/s
#define ULP_BRIDGE_SLOW_SAMPLES 12u   // ~0.12 s; aliasing would need ~6 turns/s average
#define ULP_BRIDGE_FAST_SAMPLES 1u    // aliasing would need ~37 turns/s

static inline uint32_t ulp_abs32(int32_t v) { return v < 0 ? 0u - (uint32_t)v : (uint32_t)v; }

// Monotonic octant interpolation: exact at quadrant and diagonal boundaries.
static inline int32_t ulp_phase_from_xy(int32_t x, int32_t y) {
  uint32_t ax = ulp_abs32(x), ay = ulp_abs32(y);
  uint32_t oct = ax >= ay ? (ay * 8192u) / ax
                          : 16384u - (ax * 8192u) / ay;
  if (x >= 0) return y >= 0 ? (int32_t)oct : (int32_t)(65536 - oct) & 65535;
  return y >= 0 ? 32768 - (int32_t)oct : 32768 + (int32_t)oct;
}

// One unusable sample (rejected, outside the field box, or not measured).
static inline void ulp_track_gap(UlpPhaseTracker *t) {
  if (!t->phase_valid) return;
  const uint32_t limit = t->last_step < ULP_BRIDGE_SLOW_STEP ? ULP_BRIDGE_SLOW_SAMPLES : ULP_BRIDGE_FAST_SAMPLES;
  if (++t->reject_run > limit) { t->phase_valid = 0; t->reject_run = 0; }
}

static inline int ulp_track_sample(UlpPhaseTracker *t, int32_t raw_a, int32_t raw_b) {
  if (t->radius_a <= 0 || t->radius_b <= 0) { t->phase_valid = 0; return 0; }
  int32_t x = (raw_a - t->center_a) * 4096 / t->radius_a;
  int32_t y = (raw_b - t->center_b) * 4096 / t->radius_b;
  // Clamp out-of-range readings before squaring to avoid overflow.
  if (x < -10240 || x > 10240 || y < -10240 || y > 10240) {
    ++t->rejected; ulp_track_gap(t); return 0;
  }
  int32_t norm2 = x * x + y * y;
  if (norm2 < 819 * 819 || norm2 > 10240 * 10240) {
    ++t->rejected; ulp_track_gap(t); return 0;
  }
  int32_t next = ulp_phase_from_xy(x, y);
  if (!t->phase_valid) {
    // Fresh start: speed unknown, so bridge only briefly until a step is seen.
    t->phase = next; t->phase_valid = 1; t->reject_run = 0; t->last_step = 0xFFFFu;
    return 1;
  }
  int32_t delta = next - t->phase;
  if (delta > 32768) delta -= 65536;
  if (delta < -32768) delta += 65536;
  if (ulp_abs32(delta) > 16384) { ++t->rejected; ulp_track_gap(t); return 0; }
  t->reject_run = 0;
  // Below the deadband the phase is not moved, so slow creep accumulates
  // against it; the step since the last commit is what the disc has turned.
  t->last_step = (uint16_t)ulp_abs32(delta);
  if (ulp_abs32(delta) < 157) return 1;
  t->phase = next; t->turns_q16 += delta;
  return 1;
}
