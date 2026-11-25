#include <cassert>
#include <cmath>
#include "battery_filter.h"

int main() {
  assert(median_of_3(1, 2, 3) == 2 && median_of_3(3, 1, 2) == 2 && median_of_3(2, 3, 1) == 2);
  BatteryFilter f;
  f.reset();
  assert(std::isnan(f.reported));
  // First sample is reported immediately.
  assert(f.add(4.10f) && f.reported == 4.10f);
  // Held until WINDOW samples have accumulated since the last report.
  for (unsigned i = 1; i < BatteryFilter::WINDOW; ++i) assert(!f.add(i % 5 == 0 ? 3.50f : 4.00f));
  assert(f.reported == 4.10f);
  // A radio-sag outlier every fifth sample does not move the median.
  assert(f.add(4.00f) && f.reported == 4.00f);
  // NaN samples are ignored.
  assert(!f.add(NAN) && f.reported == 4.00f);
  return 0;
}
