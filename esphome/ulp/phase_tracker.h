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
  int64_t turns_q16;
  uint32_t phase_valid, rejected;
} UlpPhaseTracker;

static inline uint32_t ulp_abs32(int32_t v) { return v < 0 ? 0u - (uint32_t)v : (uint32_t)v; }

// Monotonic octant interpolation: exact at quadrant and diagonal boundaries.
static inline int32_t ulp_phase_from_xy(int32_t x, int32_t y) {
  uint32_t ax = ulp_abs32(x), ay = ulp_abs32(y);
  uint32_t oct = ax >= ay ? (ay * 8192u) / ax
                          : 16384u - (ax * 8192u) / ay;
  if (x >= 0) return y >= 0 ? (int32_t)oct : (int32_t)(65536 - oct) & 65535;
  return y >= 0 ? 32768 - (int32_t)oct : 32768 + (int32_t)oct;
}

static inline int ulp_track_sample(UlpPhaseTracker *t, int32_t raw_a, int32_t raw_b) {
  if (t->radius_a <= 0 || t->radius_b <= 0) { t->phase_valid = 0; return 0; }
  int32_t x = (raw_a - t->center_a) * 4096 / t->radius_a;
  int32_t y = (raw_b - t->center_b) * 4096 / t->radius_b;
  // Clamp out-of-range readings before squaring to avoid overflow.
  if (x < -10240 || x > 10240 || y < -10240 || y > 10240) {
    t->phase_valid = 0; ++t->rejected; return 0;
  }
  int32_t norm2 = x * x + y * y;
  if (norm2 < 819 * 819 || norm2 > 10240 * 10240) {
    t->phase_valid = 0; ++t->rejected; return 0;
  }
  int32_t next = ulp_phase_from_xy(x, y);
  if (!t->phase_valid) { t->phase = next; t->phase_valid = 1; return 1; }
  int32_t delta = next - t->phase;
  if (delta > 32768) delta -= 65536;
  if (delta < -32768) delta += 65536;
  if (ulp_abs32(delta) > 16384) { t->phase_valid = 0; ++t->rejected; return 0; }
  if (ulp_abs32(delta) < 157) return 1;
  t->phase = next; t->turns_q16 += delta;
  return 1;
}
