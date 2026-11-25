#include "../water_calibration.h"
#include <cassert>
#include <cmath>
int main() {
  WaterCalibration w;
  assert(!w.begin(-1, 0));
  assert(w.begin(100.0, 10.0));
  assert(!w.finish(105.23, 10.5));
  assert(w.finish(105.23, 137.6));
  assert(std::fabs(w.cubic_feet_per_cycle - 5.23/127.6) < 1e-12);
  assert(w.direction == 1 && w.water_cubic_feet == 105.23);
  w.observe(138.6);
  const double before_reverse = w.water_cubic_feet;
  w.observe(138.0); w.observe(138.6);
  assert(w.water_cubic_feet == before_reverse);
  w.observe(139.6);
  assert(std::fabs(w.water_cubic_feet - (105.23 + 2*5.23/127.6)) < 1e-10);
  assert(w.begin(w.water_cubic_feet, 139.6));
  assert(w.finish(w.water_cubic_feet+2, 89.6));
  assert(w.direction == -1);
  double aligned = w.water_cubic_feet;
  w.observe(88.6); assert(std::fabs(w.water_cubic_feet-aligned-0.04)<1e-10);
  WaterCalibration large;
  const double start = 318977.0 + 6.0 / 100.0;
  const double end = 318977.0 + 16.0 / 100.0;
  assert(large.begin(start, 0.0));
  assert(large.finish(end, 10.0));
  assert(std::fabs(large.cubic_feet_per_cycle - 0.01) < 1e-10);
  assert(std::fabs(large.water_cubic_feet - 318977.16) < 1e-9);
}
