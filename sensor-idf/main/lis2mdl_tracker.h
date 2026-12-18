#pragma once
#include "../../esphome/ulp_calibration.h"

struct LisStartup {
  int16_t history[4096][3];
  unsigned length;
};

struct LisTracker {
  UlpAutoCal learning;
  UlpPhaseTracker phase;
  MeterCalibration calibration;
  int64_t high;
  uint32_t samples, gaps, promotions, clipped;

  void gap(LisStartup &startup) {
    startup.length = 0;
    ++gaps;
    phase.phase_valid = 0;
    if (!tracking()) ulp_ac_begin_learning(&learning, phase.turns_q16);
  }

  bool tracking() const { return calibration.valid && learning.mode == ULP_AC_TRACKING; }
  double turns() const { return phase.turns_q16 / 65536.0; }

  void push(const int16_t axes[3], LisStartup &startup) {
    if (!samples++) ulp_ac_begin_learning(&learning, 0);
    int32_t codes[3];
    for (int axis = 0; axis < 3; ++axis) {
      const double ut = axes[axis] * 0.15;
      if (std::abs(ut) > 800) {
        ++clipped;
        gap(startup);
        return;
      }
      codes[axis] = std::lround(MMC_ZERO_CODE + ut * MMC_CODES_PER_UT);
    }
    if (!calibration.valid) {
      std::copy_n(axes, 3, startup.history[startup.length % 4096]);
      ++startup.length;
    }
    ulp_ac_step(&learning, &phase, calibration.valid, calibration.axis_a, calibration.axis_b,
                0, &high, codes);
    if (tracking() || !learning.ready_mask) return;
    AutoRecalChoice choice{};
    if (!auto_recal_choose(learning, phase, calibration.valid, choice)) return;
    if (!choice.keep_old) {
      int32_t center[3], radius[3];
      if (!meter_to_ulp_box(choice.cal, center, radius)) return;
      calibration = choice.cal;
      phase = choice.tracker;
      if (!promotions && !gaps) {
        UlpPhaseTracker replay{};
        if (meter_to_ulp_calibration(calibration, replay)) {
          const unsigned first = startup.length > 4096 ? startup.length - 4096 : 0;
          for (unsigned index = first; index < startup.length; ++index) {
            const auto &record = startup.history[index % 4096];
            const auto code = [&](int axis) {
              return int32_t(std::lround(MMC_ZERO_CODE + record[axis] * 0.15 * MMC_CODES_PER_UT));
            };
            ulp_track_sample(&replay, code(calibration.axis_a), code(calibration.axis_b));
          }
          if (!replay.rejected && std::abs(replay.turns_q16) >= std::abs(phase.turns_q16))
            phase = replay;
        }
      }
      ulp_ac_set_box(&learning, center, radius);
    }
    ++promotions;
    ulp_ac_begin_tracking(&learning, phase.turns_q16, high);
  }
};
