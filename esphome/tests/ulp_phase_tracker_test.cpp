#include "../ulp/phase_tracker.h"
#include <cassert>
#include <cmath>
#include <cstdlib>
int main() {
  UlpPhaseTracker t{}; t.center_a = 131072; t.center_b = 131072;
  t.radius_a = 8000; t.radius_b = 4000;
  constexpr double pi = 3.14159265358979323846;
  for (int i = 0; i <= 1000; ++i) {
    const double a = i * 2 * pi / 100;
    assert(ulp_track_sample(&t, int32_t(t.center_a + t.radius_a * cos(a)), int32_t(t.center_b + t.radius_b * sin(a))));
  }
  assert(std::llabs(t.turns_q16 - 10LL*65536) < 300);
  const int64_t prior = t.turns_q16;
  for (int i = 0; i < 100; ++i) ulp_track_sample(&t, t.center_a + t.radius_a, t.center_b);
  assert(t.turns_q16 == prior);
  assert(!ulp_track_sample(&t, t.center_a, t.center_b));
  assert(t.rejected == 1 && !t.phase_valid);
  UlpPhaseTracker reverse{}; reverse.radius_a = 10000; reverse.radius_b = 10000;
  for (int i = 0; i <= 200; ++i) {
    const double a = -i * 2 * pi / 100;
    assert(ulp_track_sample(&reverse, int32_t(10000 * cos(a)), int32_t(10000 * sin(a))));
  }
  assert(std::llabs(reverse.turns_q16 + 2LL*65536) < 300);
  UlpPhaseTracker too_fast{}; too_fast.radius_a = too_fast.radius_b = 10000;
  assert(ulp_track_sample(&too_fast, 10000, 0));
  assert(!ulp_track_sample(&too_fast, -10000, 0));
  assert(too_fast.rejected == 1 && too_fast.turns_q16 == 0);
  UlpPhaseTracker fast{}; fast.radius_a = fast.radius_b = 10000;
  // Ten rotations per second at 200 samples/s: 20 samples per turn.
  for (int i = 0; i <= 200; ++i) {
    const double a = i * 2 * pi / 20;
    assert(ulp_track_sample(&fast, int32_t(10000 * cos(a)), int32_t(10000 * sin(a))));
  }
  assert(std::llabs(fast.turns_q16 - 10LL * 65536) < 300);
  assert(fast.rejected == 0);
}
