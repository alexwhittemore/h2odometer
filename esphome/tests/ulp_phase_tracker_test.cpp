#include "../ulp/phase_tracker.h"
#include <cassert>
#include <cmath>
#include <cstdlib>
static_assert(sizeof(UlpPhaseTracker) == 40, "bridging fields must fit in the old padding");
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
  // One unusable sample keeps the phase; a long run of them starts afresh.
  assert(!ulp_track_sample(&t, t.center_a, t.center_b));
  assert(t.rejected == 1 && t.phase_valid && t.reject_run == 1);
  for (unsigned i = 0; i < ULP_BRIDGE_SLOW_SAMPLES; ++i) ulp_track_sample(&t, t.center_a, t.center_b);
  assert(!t.phase_valid && t.turns_q16 == prior);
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
  // A single noisy jump is skipped and the next sample continues from before it.
  // (The phase is exact at multiples of 45 degrees; use one.)
  assert(ulp_track_sample(&too_fast, 7071, 7071));
  assert(std::llabs(too_fast.turns_q16 - 8192) < 50);
  UlpPhaseTracker fast{}; fast.radius_a = fast.radius_b = 10000;
  // Ten rotations per second at 200 samples/s: 20 samples per turn.
  for (int i = 0; i <= 200; ++i) {
    const double a = i * 2 * pi / 20;
    assert(ulp_track_sample(&fast, int32_t(10000 * cos(a)), int32_t(10000 * sin(a))));
  }
  assert(std::llabs(fast.turns_q16 - 10LL * 65536) < 300);
  assert(fast.rejected == 0);

  // Slow flow through a weak spot: 0.1 turn/s at 100 samples/s, and every
  // pass through a 3-degree sector of weak field is rejected (~8 samples).
  // The rotation across it is bridged, so ten turns count as ten.
  UlpPhaseTracker weak{}; weak.radius_a = weak.radius_b = 10000;
  int weak_rejected = 0;
  for (int i = 0; i <= 10000; ++i) {
    const double turns = i * 0.001, a = turns * 2 * pi;
    const double in_turn = turns - std::floor(turns);
    const double r = (in_turn > 0.40 && in_turn < 0.40 + 3.0 / 360) ? 1000 : 10000;  // below the 0.2 minimum
    if (!ulp_track_sample(&weak, int32_t(r * cos(a)), int32_t(r * sin(a)))) ++weak_rejected;
  }
  assert(weak_rejected >= 70);
  assert(std::llabs(weak.turns_q16 - 10LL * 65536) < 300);

  // A fast disc bridges only a few samples: ten turns/s (0.05 turn/sample)
  // with eight samples lost gives up and restarts rather than guess.
  UlpPhaseTracker gap{}; gap.radius_a = gap.radius_b = 10000;
  for (int i = 0; i <= 40; ++i) ulp_track_sample(&gap, int32_t(10000 * cos(i * 0.05 * 2 * pi)), int32_t(10000 * sin(i * 0.05 * 2 * pi)));
  assert(gap.last_step > ULP_BRIDGE_SLOW_STEP);
  for (int i = 0; i < 8; ++i) ulp_track_sample(&gap, 0, 0);
  assert(!gap.phase_valid);

  // A missed measurement on a slow disc is bridged too.
  UlpPhaseTracker missed{}; missed.radius_a = missed.radius_b = 10000;
  for (int i = 0; i <= 100; ++i) ulp_track_sample(&missed, int32_t(10000 * cos(i * 0.001 * 2 * pi)), int32_t(10000 * sin(i * 0.001 * 2 * pi)));
  for (int i = 0; i < 5; ++i) ulp_track_gap(&missed);
  assert(missed.phase_valid);
  assert(ulp_track_sample(&missed, 7071, 7071));  // 1/8 turn
  assert(std::llabs(missed.turns_q16 - 8192) < 50);
}
