#include "../ulp_calibration.h"
#include <cassert>
#include <cmath>
int main() {
  MeterCalibration cal{}; UlpPhaseTracker tracker{};
  assert(!meter_to_ulp_calibration(cal, tracker));
  cal.valid = true; cal.axis_a = 0; cal.axis_b = 2;
  cal.center[0] = -25; cal.center[2] = 15;
  cal.radius[0] = 45; cal.radius[2] = 20;
  assert(meter_to_ulp_calibration(cal, tracker));
  constexpr double pi = 3.14159265358979323846;
  for (int n = 0; n <= 400; ++n) {
    double phase = 2*pi*n/100;
    int32_t x = int32_t(std::lround(131072 + (-25 + 45*std::cos(phase))*163.84));
    int32_t z = int32_t(std::lround(131072 + (15 + 20*std::sin(phase))*163.84));
    assert(ulp_track_sample(&tracker, x, z));
  }
  assert(std::fabs(double(tracker.turns_q16)/65536 - 4) < 0.005);
  cal.axis_b = 0; assert(!meter_to_ulp_calibration(cal, tracker));
  cal.axis_b = 2; cal.radius[0] = 0; assert(!meter_to_ulp_calibration(cal, tracker));
}
