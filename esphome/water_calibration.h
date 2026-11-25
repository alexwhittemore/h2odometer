#pragma once
#include <cmath>
#include <cstdint>

// Ongoing volume calibration from mechanical meter readings.
//
// Each reading the user enters sets the reported total to that reading (the
// "anchor"). The first reading also starts a calibration baseline; each later
// reading recalculates the volume per magnetic cycle from all the water the
// meter recorded since the baseline, so the estimate improves as the baseline
// grows. Between readings:
//   total = anchor reading + (furthest forward cycle - anchor cycle) * factor.
// Cycles are the sensor's signed magnetic-cycle coordinate; direction (+1/-1)
// says which way is forward and is 0 until it has been observed.
//
// Plain data, so it can be copied into RTC memory and the NVS checkpoint.
struct WaterCalibration {
  // Starting factor before the first calibration: Badger Recordall Model 40,
  // ~22.45 nutations per gallon, 7.48052 gal/ft3, two magnetic cycles per
  // nutation (observed on the prototype; 0.00297 ft3/cycle measured).
  static constexpr double DEFAULT_CUBIC_FEET_PER_CYCLE = 1.0 / (22.45 * 7.48052 * 2.0);
  // Water needed since the baseline before a reading recalculates the factor.
  static constexpr double MIN_CALIBRATION_FT3 = 1.0;
  // Largest change from a measured factor a reading may imply; beyond it the
  // reading is taken to be a typo or a moved sensor and restarts the baseline.
  static constexpr double MAX_FACTOR_CHANGE = 0.10;
  // Movement from the anchor that fixes the forward direction when unknown.
  static constexpr double DIRECTION_CYCLES = 20.0;

  enum Status : int32_t {
    NONE = 0,
    BASELINE = 1,      // total set; calibration baseline started here
    ALIGNED = 2,       // total set; too little water since the baseline to recalibrate
    CALIBRATED = 3,    // total set and volume per cycle recalculated
    FLOWING = 4,       // total set; calibration skipped because water was flowing
    RESTARTED = 5,     // total set; reading didn't fit the baseline, so it restarted here
    INVALID = -1,      // unusable reading, or no magnetic calibration
  };

  double cubic_feet_per_cycle = DEFAULT_CUBIC_FEET_PER_CYCLE;
  bool factor_measured = false;
  int32_t direction = 0;
  bool valid = false;  // a reading has been applied, so the total is meaningful
  double anchor_reading = 0.0, anchor_cycle = 0.0;
  double high_water_cycle = 0.0;  // furthest forward position (cycle * direction)
  bool baseline_valid = false;
  double baseline_reading = 0.0, baseline_cycle = 0.0;
  double water_cubic_feet = 0.0;
  uint32_t last_request = 0;  // base request id most recently processed
  int32_t status = NONE;

  // Feeds the furthest forward cycle (or the current cycle while direction is
  // unknown). Returns true when this call determined the direction.
  bool observe(double cycle) {
    if (!valid || !std::isfinite(cycle)) return false;
    bool found_direction = false;
    if (direction == 0) {
      const double moved = cycle - anchor_cycle;
      if (std::fabs(moved) < DIRECTION_CYCLES) return false;
      direction = moved > 0 ? 1 : -1;
      high_water_cycle = anchor_cycle * direction;
      found_direction = true;
    }
    const double forward = cycle * direction;
    if (forward > high_water_cycle) high_water_cycle = forward;
    update_total();
    return found_direction;
  }

  // Applies a mechanical meter reading taken at `cycle`. The total always
  // becomes the reading. `flowing` means water was moving when the reading was
  // captured, so it is too imprecise to calibrate from.
  Status apply_reading(double reading, double cycle, bool flowing) {
    if (!std::isfinite(reading) || reading < 0 || !std::isfinite(cycle)) return finish(INVALID);
    if (!baseline_valid) return start_baseline(reading, cycle, flowing, BASELINE);
    const double volume = reading - baseline_reading;
    const double moved = cycle - baseline_cycle;
    // A reading below the baseline, or far from what a measured calibration
    // predicts, means a typo or a moved sensor: keep the factor, restart here.
    bool fits = volume >= 0;
    if (fits && factor_measured) {
      const double predicted = std::fabs(moved) * cubic_feet_per_cycle;
      const bool backwards = direction != 0 && moved * direction < 0 && std::fabs(moved) >= 1.0;
      fits = !backwards && std::fabs(volume - predicted) <= MAX_FACTOR_CHANGE * std::fmax(predicted, MIN_CALIBRATION_FT3);
    }
    if (!fits) return start_baseline(reading, cycle, flowing, RESTARTED);
    align(reading, cycle);
    if (flowing) return finish(FLOWING);
    if (volume < MIN_CALIBRATION_FT3 || std::fabs(moved) < 1.0) return finish(ALIGNED);
    cubic_feet_per_cycle = volume / std::fabs(moved);
    factor_measured = true;
    direction = moved > 0 ? 1 : -1;
    high_water_cycle = cycle * direction;
    return finish(CALIBRATED);
  }

  // A new magnetic calibration changes the cycle coordinate: positions and
  // direction no longer apply. The factor is kept as a starting estimate.
  void reference_changed() {
    valid = false;
    baseline_valid = false;
    factor_measured = false;
    direction = 0;
    status = NONE;
  }

  // From firmware before 0.2.0: a measured factor, total and high-water mark.
  void migrate(double factor, double total, double high, int32_t dir, bool was_valid) {
    *this = WaterCalibration{};
    if (!was_valid || !(factor > 0) || (dir != 1 && dir != -1)) return;
    cubic_feet_per_cycle = factor;
    factor_measured = true;
    direction = dir;
    valid = true;
    anchor_reading = water_cubic_feet = total;
    high_water_cycle = high;
    anchor_cycle = high * dir;
  }

 private:
  Status start_baseline(double reading, double cycle, bool flowing, Status started) {
    align(reading, cycle);
    // A reading taken while water flows is too imprecise to anchor a baseline.
    baseline_valid = !flowing;
    baseline_reading = reading;
    baseline_cycle = cycle;
    return finish(flowing ? FLOWING : started);
  }
  void align(double reading, double cycle) {
    valid = true;
    anchor_reading = water_cubic_feet = reading;
    anchor_cycle = cycle;
    high_water_cycle = cycle * direction;
  }
  void update_total() {
    if (!valid || direction == 0) return;
    water_cubic_feet = anchor_reading + (high_water_cycle - anchor_cycle * direction) * cubic_feet_per_cycle;
  }
  Status finish(Status s) {
    status = s;
    return s;
  }
};
static WaterCalibration water;

static constexpr double GALLONS_PER_CUBIC_FOOT = 7.48052;
// Average flow over a report interval from the disc's net movement (so
// readings that realign the total don't register as flow). Forward motion
// only once the direction is known; either way while it is not.
inline double flow_gallons_per_minute(double cycles_moved, int32_t direction, double cubic_feet_per_cycle,
                                      double seconds) {
  if (!std::isfinite(cycles_moved) || !(seconds > 0)) return NAN;
  const double forward = direction ? std::fmax(0.0, cycles_moved * direction) : std::fabs(cycles_moved);
  return forward * cubic_feet_per_cycle * GALLONS_PER_CUBIC_FOOT * 60.0 / seconds;
}
