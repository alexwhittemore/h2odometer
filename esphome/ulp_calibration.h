#pragma once
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include "meter_algorithm.h"
#if __has_include("ulp/auto_cal.h")
#include "ulp/auto_cal.h"
#else
#include "auto_cal.h"
#endif

// Calibration values are in microtesla; MMC5983 raw codes have a 131072
// zero-field offset and 163.84 counts per microtesla.
static constexpr double MMC_ZERO_CODE = 131072.0;
static constexpr double MMC_CODES_PER_UT = 163.84;

inline bool meter_to_ulp_calibration(const MeterCalibration &cal, UlpPhaseTracker &out) {
  if (!cal.valid || cal.axis_a >= 3 || cal.axis_b >= 3 || cal.axis_a == cal.axis_b) return false;
  const auto a = cal.axis_a, b = cal.axis_b;
  if (!std::isfinite(cal.center[a]) || !std::isfinite(cal.center[b]) ||
      !std::isfinite(cal.radius[a]) || !std::isfinite(cal.radius[b]) ||
      cal.radius[a] < 1.0f || cal.radius[b] < 1.0f ||
      std::fabs(cal.center[a]) > 800.0f || std::fabs(cal.center[b]) > 800.0f ||
      cal.radius[a] > 800.0f || cal.radius[b] > 800.0f) return false;
  out.center_a = int32_t(std::lround(MMC_ZERO_CODE + double(cal.center[a]) * MMC_CODES_PER_UT));
  out.center_b = int32_t(std::lround(MMC_ZERO_CODE + double(cal.center[b]) * MMC_CODES_PER_UT));
  out.radius_a = int32_t(std::lround(double(cal.radius[a]) * MMC_CODES_PER_UT));
  out.radius_b = int32_t(std::lround(double(cal.radius[b]) * MMC_CODES_PER_UT));
  return out.radius_a > 0 && out.radius_b > 0;
}

// All three axes' center and range in raw codes, for the ULP's 3-D box check.
inline bool meter_to_ulp_box(const MeterCalibration &cal, int32_t center[3], int32_t radius[3]) {
  if (!cal.valid) return false;
  for (int i = 0; i < 3; ++i) {
    if (!std::isfinite(cal.center[i]) || !std::isfinite(cal.radius[i]) || std::fabs(cal.center[i]) > 800.0f ||
        cal.radius[i] < 0.0f || cal.radius[i] > 800.0f) return false;
    center[i] = int32_t(std::lround(MMC_ZERO_CODE + double(cal.center[i]) * MMC_CODES_PER_UT));
    radius[i] = int32_t(std::lround(double(cal.radius[i]) * MMC_CODES_PER_UT));
  }
  return true;
}

// The main CPU's decision once the ULP has a ready candidate (ulp/auto_cal.h).
struct AutoRecalChoice {
  bool keep_old;            // the previous calibration counted the same turns
  int pair;                 // candidate used
  int64_t credited_q16;     // turns the candidate counted since its box settled
  MeterCalibration cal;     // new calibration (when !keep_old)
  UlpPhaseTracker tracker;  // active tracker state to continue with (when !keep_old)
};

// Picks the ready candidate with the strongest signal (largest smaller
// half-range, as a manual calibration picks its axes). Keeps the previous
// calibration if it counted within 10% of the candidate's turns over the
// same span. Otherwise the count continues from where learning began plus
// the turns the candidate counted.
inline bool auto_recal_choose(const UlpAutoCal &ac, const UlpPhaseTracker &active, bool active_valid,
                              AutoRecalChoice &out) {
  int best = -1;
  int32_t best_radius = 0;
  uint32_t best_bins = 0;
  for (int p = 0; p < 3; ++p) {
    if (!(ac.ready_mask & (1u << p))) continue;
    const int a = ulp_ac_pair_a(p), b = ulp_ac_pair_b(p);
    const int32_t r = std::min(ac.hi[a] - ac.lo[a], ac.hi[b] - ac.lo[b]) / 2;
    const uint32_t bins = ulp_ac_bits(ac.cand[p].coverage);
    if (best < 0 || r > best_radius || (r == best_radius && bins > best_bins)) {
      best = p; best_radius = r; best_bins = bins;
    }
  }
  if (best < 0) return false;
  const UlpCandidate &c = ac.cand[best];
  out = AutoRecalChoice{};
  out.pair = best;
  out.credited_q16 = c.t.turns_q16 - c.base_q16;
  if (active_valid) {
    const int64_t old_turns = std::llabs(active.turns_q16 - c.active_base_q16);
    const int64_t new_turns = std::llabs(out.credited_q16);
    out.keep_old = old_turns * 10 >= new_turns * 9 && old_turns * 10 <= new_turns * 11;
  }
  if (out.keep_old) return true;
  MeterCalibration cal{};
  for (int i = 0; i < 3; ++i) {
    cal.center[i] = float((0.5 * (double(ac.lo[i]) + double(ac.hi[i])) - MMC_ZERO_CODE) / MMC_CODES_PER_UT);
    cal.radius[i] = float(0.5 * (double(ac.hi[i]) - double(ac.lo[i])) / MMC_CODES_PER_UT);
  }
  cal.axis_a = uint8_t(ulp_ac_pair_a(best));
  cal.axis_b = uint8_t(ulp_ac_pair_b(best));
  cal.valid = true;
  UlpPhaseTracker t{};
  if (!meter_to_ulp_calibration(cal, t)) return false;
  t.phase = c.t.phase;
  t.phase_valid = c.t.phase_valid;
  t.reject_run = c.t.reject_run;
  t.last_step = c.t.last_step;
  t.turns_q16 = ac.learn_start_q16 + out.credited_q16;
  t.rejected = active.rejected;
  out.cal = cal;
  out.tracker = t;
  return true;
}
