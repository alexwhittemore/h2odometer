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
// Counting gaps. When the sensor may have missed water (a cold boot, which
// loses counts since the last checkpoint) or was moved and recalibrated
// magnetically, the volume per cycle still holds: it belongs to the meter,
// not to the sensor's position. The calibration so far is kept as a closed
// segment (water and cycles between the baseline and the last reading before
// the gap), the next reading only sets the total (it starts a new baseline),
// and later readings refine the factor from the closed segments plus the new
// one. A move also resets the direction; the total keeps counting with the
// same factor once the direction is seen again.
//
// A move can change how many magnetic cycles the sensor sees per disc
// nutation, which makes every later reading disagree with the factor. Two
// spans in a row that disagree with it but agree with each other (within
// MAX_FACTOR_CHANGE) replace the factor (FACTOR_REPLACED). A single typo
// never does.
//
// Plain data, so it can be copied into RTC memory and the NVS checkpoint.
struct WaterCalibrationV2;
struct WaterCalibration {
  // Starting factor before the first calibration: Badger Recordall Model 40,
  // ~22.45 nutations per gallon, 7.48052 gal/ft3, two magnetic cycles per
  // nutation (observed on the prototype; 0.00297 ft3/cycle measured).
  static constexpr double DEFAULT_CUBIC_FEET_PER_CYCLE = 1.0 / (22.45 * 7.48052 * 2.0);
  // Water needed (including closed segments) before a reading recalculates
  // the factor.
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
    FACTOR_REPLACED = 6,  // total set; two spans agreed on a different volume per cycle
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
  // Latest reading in the current segment that fit and was taken with no
  // flow: where the segment ends if a gap closes it.
  bool point_valid = false;
  double point_reading = 0.0, point_cycle = 0.0;
  // Closed segments: water and cycles that still count toward the factor.
  double carried_volume = 0.0, carried_cycles = 0.0;
  // Factor implied by the last span that didn't fit (0: none).
  double suspect_factor = 0.0;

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
    if (!fits) {
      const double implied = !flowing && volume >= MIN_CALIBRATION_FT3 && std::fabs(moved) >= 1.0
          ? volume / std::fabs(moved) : 0.0;
      if (suspect_factor > 0 && implied > 0 &&
          std::fabs(implied - suspect_factor) <= MAX_FACTOR_CHANGE * suspect_factor) {
        // Keep this span's baseline (the reading that first disagreed) so
        // later readings refine the new factor from there.
        cubic_feet_per_cycle = implied;
        factor_measured = true;
        carried_volume = carried_cycles = 0.0;
        suspect_factor = 0.0;
        direction = moved > 0 ? 1 : -1;
        align(reading, cycle);
        set_point(reading, cycle);
        return finish(FACTOR_REPLACED);
      }
      suspect_factor = implied;
      carried_volume = carried_cycles = 0.0;
      return start_baseline(reading, cycle, flowing, RESTARTED);
    }
    suspect_factor = 0.0;
    align(reading, cycle);
    if (flowing) return finish(FLOWING);
    set_point(reading, cycle);
    const double total_volume = carried_volume + volume;
    if (total_volume < MIN_CALIBRATION_FT3 || std::fabs(moved) < 1.0) return finish(ALIGNED);
    cubic_feet_per_cycle = total_volume / (carried_cycles + std::fabs(moved));
    factor_measured = true;
    direction = moved > 0 ? 1 : -1;
    high_water_cycle = cycle * direction;
    return finish(CALIBRATED);
  }

  // The sensor may have missed water (cold boot): close the calibration
  // segment so no span crosses the gap. The total and factor are unchanged;
  // the next reading only sets the total.
  void count_gap() {
    if (baseline_valid && point_valid) {
      carried_volume += point_reading - baseline_reading;
      carried_cycles += std::fabs(point_cycle - baseline_cycle);
    }
    baseline_valid = false;
    point_valid = false;
    suspect_factor = 0.0;
  }

  // A new magnetic calibration (the sensor moved) changes the cycle
  // coordinate: close the segment, keep the factor and the total, and count
  // on from `cycle` once the direction is seen again.
  void sensor_moved(double cycle) {
    count_gap();
    direction = 0;
    high_water_cycle = 0.0;
    if (!valid || !std::isfinite(cycle)) return;
    anchor_reading = water_cubic_feet;
    anchor_cycle = cycle;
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

  // From firmware 0.2.0 to 0.3.x (checkpoint version 2).
  inline void migrate(const WaterCalibrationV2 &old);

 private:
  Status start_baseline(double reading, double cycle, bool flowing, Status started) {
    align(reading, cycle);
    // A reading taken while water flows is too imprecise to anchor a baseline.
    baseline_valid = !flowing;
    baseline_reading = reading;
    baseline_cycle = cycle;
    point_valid = false;
    return finish(flowing ? FLOWING : started);
  }
  void align(double reading, double cycle) {
    valid = true;
    anchor_reading = water_cubic_feet = reading;
    anchor_cycle = cycle;
    high_water_cycle = cycle * direction;
  }
  void set_point(double reading, double cycle) {
    point_valid = true;
    point_reading = reading;
    point_cycle = cycle;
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

// WaterCalibration's layout in firmware 0.2.0 to 0.3.x, as stored in version 2
// checkpoints.
struct WaterCalibrationV2 {
  double cubic_feet_per_cycle;
  bool factor_measured;
  int32_t direction;
  bool valid;
  double anchor_reading, anchor_cycle;
  double high_water_cycle;
  bool baseline_valid;
  double baseline_reading, baseline_cycle;
  double water_cubic_feet;
  uint32_t last_request;
  int32_t status;
};

inline void WaterCalibration::migrate(const WaterCalibrationV2 &old) {
  *this = WaterCalibration{};
  cubic_feet_per_cycle = old.cubic_feet_per_cycle;
  factor_measured = old.factor_measured;
  direction = old.direction;
  valid = old.valid;
  anchor_reading = old.anchor_reading;
  anchor_cycle = old.anchor_cycle;
  high_water_cycle = old.high_water_cycle;
  baseline_valid = old.baseline_valid;
  baseline_reading = old.baseline_reading;
  baseline_cycle = old.baseline_cycle;
  water_cubic_feet = old.water_cubic_feet;
  last_request = old.last_request;
  status = old.status;
}

static WaterCalibration water;

static constexpr double GALLONS_PER_CUBIC_FOOT = 7.48052;
// Movement between reports below this is phase noise, not flow (1/10 cycle:
// ~0.013 gpm over 10 s, ~0.001 gpm over the 120 s idle period).
static constexpr double FLOW_DEADBAND_CYCLES = 0.1;
// Average flow over a report interval from the disc's net movement (so
// readings that realign the total don't register as flow). Forward motion
// only once the direction is known; either way while it is not.
inline double flow_gallons_per_minute(double cycles_moved, int32_t direction, double cubic_feet_per_cycle,
                                      double seconds) {
  if (!std::isfinite(cycles_moved) || !(seconds > 0)) return NAN;
  const double forward = direction ? std::fmax(0.0, cycles_moved * direction) : std::fabs(cycles_moved);
  // A stopped disc still wobbles by a few hundredths of a cycle; report 0.
  if (forward < FLOW_DEADBAND_CYCLES) return 0.0;
  return forward * cubic_feet_per_cycle * GALLONS_PER_CUBIC_FOOT * 60.0 / seconds;
}
