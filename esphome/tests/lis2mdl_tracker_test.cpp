#include "../../sensor-idf/main/lis2mdl_tracker.h"
#include <cassert>

int main() {
  for (int direction : {-1, 1}) {
    LisTracker tracker{};
    LisStartup startup{};
    for (int sample = 0; sample < 6500; ++sample) {
      int16_t field[] = {int16_t(-220 + sample % 5), -135, 260};
      tracker.push(field, startup);
    }
    assert(!tracker.tracking() && tracker.turns() == 0);
    for (int sample = 0; sample <= 1000; ++sample) {
      const double angle = direction * 6.283185307179586 * sample / 100;
      int16_t field[] = {int16_t(-320 + std::lround(100 * std::cos(angle))),
                         int16_t(-135 + std::lround(80 * std::sin(angle))), 260};
      tracker.push(field, startup);
    }
    assert(tracker.tracking() && tracker.promotions == 1);
    assert(std::abs(tracker.turns() - direction * 10) < 0.02);
    const double before = tracker.turns();
    tracker.gap(startup);
    int16_t after[] = {-420, -135, 260};
    for (int sample = 0; sample < 5000; ++sample) tracker.push(after, startup);
    assert(tracker.turns() == before);
    int16_t clipped[] = {-32768, 0, 0};
    tracker.push(clipped, startup);
    assert(tracker.clipped == 1 && tracker.turns() == before);
  }
}
