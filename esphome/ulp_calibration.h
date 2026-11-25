#pragma once
#include <cmath>
#include <cstdint>
#include "meter_algorithm.h"
#if __has_include("ulp/phase_tracker.h")
#include "ulp/phase_tracker.h"
#else
#include "phase_tracker.h"
#endif

// Calibration values are in microtesla; MMC5983 raw codes have a 131072
// zero-field offset and 163.84 counts per microtesla.
inline bool meter_to_ulp_calibration(const MeterCalibration &cal, UlpPhaseTracker &out) {
  if (!cal.valid || cal.axis_a >= 3 || cal.axis_b >= 3 || cal.axis_a == cal.axis_b) return false;
  const auto a = cal.axis_a, b = cal.axis_b;
  if (!std::isfinite(cal.center[a]) || !std::isfinite(cal.center[b]) ||
      !std::isfinite(cal.radius[a]) || !std::isfinite(cal.radius[b]) ||
      cal.radius[a] < 1.0f || cal.radius[b] < 1.0f ||
      std::fabs(cal.center[a]) > 800.0f || std::fabs(cal.center[b]) > 800.0f ||
      cal.radius[a] > 800.0f || cal.radius[b] > 800.0f) return false;
  out.center_a = int32_t(std::lround(131072.0 + double(cal.center[a]) * 163.84));
  out.center_b = int32_t(std::lround(131072.0 + double(cal.center[b]) * 163.84));
  out.radius_a = int32_t(std::lround(double(cal.radius[a]) * 163.84));
  out.radius_b = int32_t(std::lround(double(cal.radius[b]) * 163.84));
  return out.radius_a > 0 && out.radius_b > 0;
}
