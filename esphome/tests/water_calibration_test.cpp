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

  // Sensor moved and recalibrated magnetically. The segment so far (no
  // later reading yet, so nothing) closes; the total keeps counting with the
  // same factor once the new direction is seen, counting back to the anchor.
  assert(near(w.cubic_feet_per_cycle, 0.00306) && w.factor_measured && w.baseline_reading == 2000.1);
  w.sensor_moved(-2140.0);
  assert(w.valid && w.factor_measured && w.direction == 0 && !w.baseline_valid);
  assert(w.water_cubic_feet == 2000.1 && near(w.cubic_feet_per_cycle, 0.00306));
  assert(!w.observe(-2130.0) && w.water_cubic_feet == 2000.1);  // under 20 cycles
  assert(w.observe(-2115.0) && w.direction == 1);
  assert(near(w.water_cubic_feet, 2000.1 + 25 * 0.00306));
  // The next reading only sets the total (the water used while the sensor
  // was off the meter is unknown); the factor is unchanged.
  assert(w.apply_reading(2003.0, -2115.0, false) == W::BASELINE);
  assert(w.water_cubic_feet == 2003.0 && near(w.cubic_feet_per_cycle, 0.00306) && w.factor_measured);
  assert(w.carried_volume == 0.0);

  // Segments: 2 ft3 over 650 cycles, then a gap, then 1 ft3 over 330 cycles.
  // The factor uses both segments, never the span across the gap.
  W g;
  assert(g.apply_reading(100.0, 0.0, false) == W::BASELINE);
  assert(g.apply_reading(102.0, 650.0, false) == W::CALIBRATED);
  assert(near(g.cubic_feet_per_cycle, 2.0 / 650.0));
  g.observe(700.0);
  g.count_gap();  // cold boot: counts since the last checkpoint were lost
  assert(near(g.carried_volume, 2.0) && near(g.carried_cycles, 650.0) && !g.baseline_valid);
  assert(near(g.water_cubic_feet, 102.0 + 50 * 2.0 / 650.0) && g.direction == 1);
  assert(g.apply_reading(110.0, 700.0, false) == W::BASELINE);  // offset only
  assert(near(g.cubic_feet_per_cycle, 2.0 / 650.0));
  assert(g.apply_reading(111.0, 1030.0, false) == W::CALIBRATED);
  assert(near(g.cubic_feet_per_cycle, 3.0 / 980.0));
  // A move closes this segment too; the readings after it build on all three.
  g.sensor_moved(1030.0);
  assert(near(g.carried_volume, 3.0) && near(g.carried_cycles, 980.0));
  assert(g.apply_reading(120.0, -50.0, false) == W::BASELINE);
  assert(g.apply_reading(121.0, -377.0, false) == W::CALIBRATED);
  assert(near(g.cubic_feet_per_cycle, 4.0 / 1307.0) && g.direction == -1);

  // The move halved the magnetic cycles per nutation: two spans in a row
  // agree on twice the factor, which then replaces it.
  W h;
  assert(h.apply_reading(500.0, 0.0, false) == W::BASELINE);
  assert(h.apply_reading(503.0, 1000.0, false) == W::CALIBRATED);
  h.sensor_moved(1000.0);
  assert(h.apply_reading(510.0, 1000.0, false) == W::BASELINE);
  assert(h.apply_reading(512.0, 1333.0, false) == W::RESTARTED);  // 0.006 vs 0.003
  assert(near(h.cubic_feet_per_cycle, 0.003) && h.suspect_factor > 0);
  assert(h.apply_reading(514.0, 1667.0, false) == W::FACTOR_REPLACED);
  assert(near(h.cubic_feet_per_cycle, 2.0 / 334.0) && h.factor_measured);
  assert(h.apply_reading(520.0, 2667.0, false) == W::CALIBRATED);
  assert(near(h.cubic_feet_per_cycle, 8.0 / 1334.0));
  // Disagreeing spans that also disagree with each other change nothing.
  W k;
  assert(k.apply_reading(500.0, 0.0, false) == W::BASELINE);
  assert(k.apply_reading(503.0, 1000.0, false) == W::CALIBRATED);
  assert(k.apply_reading(506.0, 1500.0, false) == W::RESTARTED);   // 0.006
  assert(k.apply_reading(507.0, 1600.0, false) == W::RESTARTED);   // 0.01
  assert(near(k.cubic_feet_per_cycle, 0.003));
  assert(k.apply_reading(510.0, 2600.0, false) == W::CALIBRATED);  // fits again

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

  // Migration from 0.2.0-0.3.x (checkpoint version 2): everything carries over.
  WaterCalibrationV2 v2{};
  v2.cubic_feet_per_cycle = 0.00301; v2.factor_measured = true; v2.direction = -1; v2.valid = true;
  v2.anchor_reading = 1000.0; v2.anchor_cycle = -5.0; v2.high_water_cycle = 8.0; v2.baseline_valid = true;
  v2.baseline_reading = 990.0; v2.baseline_cycle = 100.0; v2.water_cubic_feet = 1000.009; v2.last_request = 7;
  v2.status = W::CALIBRATED;
  W from2;
  from2.migrate(v2);
  assert(from2.cubic_feet_per_cycle == 0.00301 && from2.factor_measured && from2.direction == -1 && from2.valid);
  assert(from2.anchor_cycle == -5.0 && from2.high_water_cycle == 8.0 && from2.baseline_cycle == 100.0);
  assert(from2.water_cubic_feet == 1000.009 && from2.last_request == 7 && from2.status == W::CALIBRATED);
  assert(!from2.point_valid && from2.carried_volume == 0.0 && from2.suspect_factor == 0.0);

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
  // A stopped disc's wobble reads as no flow.
  assert(flow_gallons_per_minute(0.07, 1, 0.003, 120.0) == 0.0);
  assert(flow_gallons_per_minute(0.2, 1, 0.003, 120.0) > 0.0);
  return 0;
}
