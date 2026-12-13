#include <cassert>
#include "power_test.h"

// Verify the power-characterization schedule: the right segment and config at
// each boundary, and that it loops. Build/run:
//   c++ -std=c++17 -I. -Iulp tests/power_test_test.cpp && ./a.out

static void expect(uint64_t t_ms, PowerTestSegment seg, uint64_t cadence_us, uint32_t rate,
                   bool awake, bool oled, bool wifi, bool collecting, bool development) {
  PowerTestConfig c = power_test_segment(t_ms);
  assert(c.segment == seg);
  assert(c.cadence_us == cadence_us);
  assert(c.ulp_rate == rate);
  assert(c.stay_awake == awake);
  assert(c.oled == oled);
  assert(c.wifi == wifi);
  assert(c.collecting == collecting);
  assert(c.development == development);
}

int main() {
  const uint64_t A = PT_ACTIVE_MS;
  const uint64_t I = PT_IDLE_MS;
  const uint64_t C = PT_CALIBRATION_MS;
  const uint64_t D = PT_DEV_MS;

  // ACTIVE: deep sleep, 10 s, ULP full, everything else off.
  expect(0, PT_ACTIVE, PT_REPORT_US, 1u, false, false, false, false, false);
  expect(A - 1, PT_ACTIVE, PT_REPORT_US, 1u, false, false, false, false, false);

  // IDLE: deep sleep, 120 s, ULP gated.
  expect(A, PT_IDLE, PT_IDLE_REPORT_US, 2u, false, false, false, false, false);
  expect(A + I - 1, PT_IDLE, PT_IDLE_REPORT_US, 2u, false, false, false, false, false);

  // CALIBRATION: awake, OLED on, ULP full, collecting, no Wi-Fi.
  expect(A + I, PT_CALIBRATION, PT_REPORT_US, 1u, true, true, false, true, false);
  expect(A + I + C - 1, PT_CALIBRATION, PT_REPORT_US, 1u, true, true, false, true, false);

  // DEV: awake, OLED on, Wi-Fi on, development.
  expect(A + I + C, PT_DEV, PT_REPORT_US, 1u, true, true, true, false, true);
  expect(A + I + C + D - 1, PT_DEV, PT_REPORT_US, 1u, true, true, true, false, true);

  // Boundary distance: counts down to each segment end, resets at the next.
  assert(power_test_ms_to_boundary(0) == A);
  assert(power_test_ms_to_boundary(A - 1) == 1);
  assert(power_test_ms_to_boundary(A) == I);
  assert(power_test_ms_to_boundary(A + I - 1) == 1);
  assert(power_test_ms_to_boundary(A + I) == C);
  assert(power_test_ms_to_boundary(A + I + C) == D);
  assert(power_test_ms_to_boundary(PT_CYCLE_MS + A) == I);  // loops

  // Wrap: one full cycle later returns to ACTIVE, and the schedule keeps looping.
  assert(PT_CYCLE_MS == A + I + C + D);
  expect(PT_CYCLE_MS, PT_ACTIVE, PT_REPORT_US, 1u, false, false, false, false, false);
  expect(PT_CYCLE_MS + A, PT_IDLE, PT_IDLE_REPORT_US, 2u, false, false, false, false, false);
  expect(5 * PT_CYCLE_MS + A + I, PT_CALIBRATION, PT_REPORT_US, 1u, true, true, false, true, false);

  return 0;
}
