#include "../../sensor-idf/main/lis_meter.h"
#include <cassert>
int main() {
  for (int dir : {-1, 1}) {
    LisMeter meter{};
    LisShared s{};
    ulp_ac_begin_learning(&s.learning, 0);
    const v4::Request req{12, v4::reading, 1234000};
    assert(!meter.apply(req, false));
    for (int i = 0; i <= 41500; ++i) {
      double angle = dir * 6.283185307179586 * i / 100;
      int32_t raw[] = {int32_t(131072 + 2458*cos(angle)), int32_t(131072 + 1966*sin(angle)), 131072};
      ulp_ac_step(&s.learning, &s.phase, s.valid, s.axis_a, s.axis_b, s.direction, &s.high, raw);
      ++s.samples;
      if (i % 500 == 0) meter.sync(s);
      if (i == 4500) {
        assert(meter.water.direction == dir);
        const double increase = meter.water.water_cubic_feet - 1234;
        assert(fabs(increase - 30 * meter.water.cubic_feet_per_cycle) < 0.001);
      }
      if (i == 1500) {
        assert(meter.tracker.tracking() && !meter.water.valid);
        assert(meter.apply(req, false) && !meter.apply(req, false));
        assert(meter.water.water_cubic_feet == 1234);
        s = {};
        meter.restore(s);
      }
    }
    assert(meter.water.direction == dir);
    // 400 full turns since the first reading, in either orientation.
    assert(meter.apply({13, v4::reading, 1235200}, false));
    assert(meter.water.factor_measured && meter.water.status == WaterCalibration::CALIBRATED);
    assert(fabs(meter.water.cubic_feet_per_cycle - 0.003) < 0.000001);
    assert(!meter.apply({14, v4::reading, v4::max_mcf+1}, false));
    assert(meter.acknowledged == 13);
    assert(fabs(meter.water.water_cubic_feet - 1235.2) < 0.001);
  }
}
