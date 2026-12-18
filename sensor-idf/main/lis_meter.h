#pragma once
#include "lis2mdl_tracker.h"
#include "../../esphome/water_calibration.h"
#include "../../esphome/v4_link.h"
#include "lis_shared.h"

// Persistent V4 state. Only the main CPU promotes a candidate or applies a
// reading. The ULP owns phase and learning while the CPU sleeps.
struct LisMeter {
  LisTracker tracker{};
  WaterCalibration water{};
  uint16_t acknowledged = 0;

  void restore(LisShared &s) const {
    s.phase = tracker.phase;
    s.learning = tracker.learning;
    s.high = tracker.high;
    s.valid = tracker.calibration.valid;
    s.axis_a = tracker.calibration.axis_a;
    s.axis_b = tracker.calibration.axis_b;
    s.direction = water.direction;
    s.samples = tracker.samples;
    s.clipped = tracker.clipped;
    s.errors = tracker.gaps;
    s.quiet = 0;
  }

  bool sync(LisShared &s) {
    tracker.phase = s.phase;
    tracker.learning = s.learning;
    tracker.high = s.high;
    tracker.samples = s.samples;
    tracker.gaps = s.errors;
    tracker.clipped = s.clipped;
    const bool was_valid = tracker.calibration.valid;
    bool save = false;
    AutoRecalChoice choice{};
    if (s.learning.mode == ULP_AC_LEARNING && s.learning.ready_mask &&
        auto_recal_choose(s.learning, s.phase, was_valid, choice)) {
      if (!choice.keep_old) {
        int32_t center[3], radius[3];
        if (!meter_to_ulp_box(choice.cal, center, radius)) return false;
        tracker.calibration = choice.cal;
        tracker.phase = s.phase = choice.tracker;
        s.valid = 1;
        s.axis_a = choice.cal.axis_a;
        s.axis_b = choice.cal.axis_b;
        ulp_ac_set_box(&s.learning, center, radius);
        if (was_valid) water.sensor_moved(tracker.turns());
        s.high = tracker.high = 0;
      }
      ++tracker.promotions;
      ulp_ac_begin_tracking(&s.learning, s.phase.turns_q16, s.high);
      tracker.learning = s.learning;
      save = true;
    }
    if (tracker.tracking()) {
      if (water.observe(tracker.turns())) save = true;
      if (water.direction && s.direction == water.direction)
        water.observe(water.direction * double(s.high) / 65536.0);
      if (s.direction != water.direction) s.high = tracker.high = s.phase.turns_q16 * water.direction;
      s.direction = water.direction;
    }
    return save;
  }

  bool apply(const v4::Request &req, bool flowing) {
    if (req.command != v4::reading || !req.token || req.token == water.last_request ||
        req.mcf > v4::max_mcf || !tracker.tracking()) return false;
    water.apply_reading(req.mcf / 1000.0, tracker.turns(), flowing);
    water.last_request = req.token;
    acknowledged = req.token;
    return true;
  }
};
