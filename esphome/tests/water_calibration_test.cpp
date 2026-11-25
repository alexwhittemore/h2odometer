#include "../water_calibration.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <type_traits>

static bool near(double a, double b, double eps = 1e-9) { return std::fabs(a - b) < eps; }

int main() {
  static_assert(std::is_trivially_copyable<WaterCalibration>::value, "stored in RTC memory and NVS");
  using W = WaterCalibration;
  const double seed = W::DEFAULT_CUBIC_FEET_PER_CYCLE;
  assert(near(seed, 0.0029773, 1e-6));

  // New install: the first reading sets the total and baseline, using the
  // seed factor; direction is found once the disc has moved far enough.
  W w;
  assert(w.apply_reading(NAN, 0, false) == W::INVALID && !w.valid);
  assert(w.apply_reading(1000.0, 5.0, false) == W::BASELINE);
  assert(w.valid && w.baseline_valid && w.water_cubic_feet == 1000.0 && w.direction == 0);
  assert(!w.observe(-10.0) && w.water_cubic_feet == 1000.0);  // under 20 cycles: unknown
  assert(w.observe(-20.0) && w.direction == -1);
  assert(near(w.water_cubic_feet, 1000.0 + 25.0 * seed));
  w.observe(-120.0);
  assert(near(w.water_cubic_feet, 1000.0 + 125.0 * seed));
  w.observe(-110.0);  // backwards motion does not reduce the total
  assert(near(w.water_cubic_feet, 1000.0 + 125.0 * seed));

  // Under 1 ft3 since the baseline: total aligned, factor unchanged.
  assert(w.apply_reading(1000.4, -130.0, false) == W::ALIGNED);
  assert(w.water_cubic_feet == 1000.4 && w.cubic_feet_per_cycle == seed && w.baseline_reading == 1000.0);

  // Enough water: factor recalculated from the baseline. An unmeasured (seed)
  // factor is not used to judge whether the reading fits.
  assert(w.apply_reading(1001.5, -495.0, false) == W::CALIBRATED);
  assert(near(w.cubic_feet_per_cycle, 1.5 / 500.0) && w.factor_measured && w.direction == -1);
  assert(w.water_cubic_feet == 1001.5);
  w.observe(-595.0);
  assert(near(w.water_cubic_feet, 1001.5 + 100.0 * 0.003));

  // A later reading uses the whole baseline: 3.06 ft3 over 1000 cycles.
  assert(w.apply_reading(1003.06, -995.0, false) == W::CALIBRATED);
  assert(near(w.cubic_feet_per_cycle, 0.00306));

  // Water flowing at the reading: total aligned, calibration untouched.
  assert(w.apply_reading(1003.4, -1105.0, true) == W::FLOWING);
  assert(w.water_cubic_feet == 1003.4 && near(w.cubic_feet_per_cycle, 0.00306) && w.baseline_reading == 1000.0);

  // A reading that doesn't fit (typo) still sets the total, keeps the factor
  // and restarts the baseline there; the next correct reading recovers.
  assert(w.apply_reading(1030.6, -1110.0, false) == W::RESTARTED);
  assert(w.water_cubic_feet == 1030.6 && near(w.cubic_feet_per_cycle, 0.00306));
  assert(w.baseline_reading == 1030.6 && w.baseline_cycle == -1110.0);
  assert(w.apply_reading(1003.5, -1120.0, false) == W::RESTARTED);  // below the (typo) baseline
  assert(w.water_cubic_feet == 1003.5 && w.baseline_reading == 1003.5 && near(w.cubic_feet_per_cycle, 0.00306));
  assert(w.apply_reading(1006.56, -2120.0, false) == W::CALIBRATED);
  assert(near(w.cubic_feet_per_cycle, 0.00306));
  // Restarting while water flows aligns the total but sets no baseline.
  assert(w.apply_reading(2000.0, -2130.0, true) == W::FLOWING && !w.baseline_valid);
  assert(w.apply_reading(2000.1, -2140.0, false) == W::BASELINE);

  // Magnetic recalibration: wait for a reading; keep the factor as a seed.
  w.reference_changed();
  assert(!w.valid && !w.factor_measured && w.direction == 0);
  w.observe(50.0);
  assert(w.water_cubic_feet == 2000.1);
  assert(w.apply_reading(2000.5, 0.0, false) == W::BASELINE);

  // Migration from 0.1.x: total keeps counting; first reading starts a baseline.
  W m;
  m.migrate(0.002971, 319124.188, 6708.0, -1, true);
  assert(m.valid && m.factor_measured && !m.baseline_valid && m.anchor_cycle == -6708.0);
  m.observe(-6718.0);
  assert(near(m.water_cubic_feet, 319124.188 + 10 * 0.002971));
  assert(m.apply_reading(319124.815, -6718.0, false) == W::BASELINE);
  assert(m.water_cubic_feet == 319124.815 && m.cubic_feet_per_cycle == 0.002971);
  // 2.0 ft3 later the meter shows 0.75% more than the old factor predicts.
  const double cycles = 2.0 / 0.002971 / 1.0075;
  assert(m.apply_reading(319126.815, -6718.0 - cycles, false) == W::CALIBRATED);
  assert(near(m.cubic_feet_per_cycle, 0.002971 * 1.0075, 1e-9));
  W bad;
  bad.migrate(0.0, 1.0, 1.0, 1, true);
  assert(!bad.valid);

  // Survives a byte copy, as RTC memory and the checkpoint store it.
  unsigned char bytes[sizeof(W)];
  std::memcpy(bytes, &m, sizeof m);
  W copy;
  std::memcpy(&copy, bytes, sizeof copy);
  assert(copy.valid && copy.water_cubic_feet == m.water_cubic_feet && copy.baseline_reading == m.baseline_reading);

  // Large readings keep sub-thousandth precision in double.
  W big;
  assert(big.apply_reading(9999999.999, 0.0, false) == W::BASELINE);
  assert(big.water_cubic_feet == 9999999.999);

  // Flow: 45 cycles at 0.00297 ft3/cycle in 10 s = 0.13365 ft3 -> ~6 gal/min.
  assert(near(flow_gallons_per_minute(-45.0, -1, 0.00297, 10.0), 45 * 0.00297 * 7.48052 * 6.0));
  assert(flow_gallons_per_minute(5.0, -1, 0.00297, 10.0) == 0.0);  // backwards
  assert(near(flow_gallons_per_minute(-45.0, 0, 0.00297, 10.0), flow_gallons_per_minute(45.0, 1, 0.00297, 10.0)));
  assert(std::isnan(flow_gallons_per_minute(1.0, 1, 0.003, 0.0)));
  assert(std::isnan(flow_gallons_per_minute(NAN, 1, 0.003, 10.0)));
  return 0;
}
