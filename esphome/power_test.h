#pragma once
#include <stdint.h>

// Power-characterization schedule (build flag WATER_POWER_TEST).
//
// A deterministic, time-scheduled walk through the sensor's distinct
// continuous-power states so a current trace (taken with USB unplugged, powered
// from the measurement instrument) can be sliced into per-mode averages WITHOUT
// needing real water, a moving magnet, or any base interaction. Each mode's draw
// is set by firmware configuration (CPU deep-sleep vs awake, report cadence, ULP
// sample rate, OLED, Wi-Fi), not by the magnetic phenomena: a magnetometer
// conversion costs the same energy on a static field as on a rotating one.
//
// The schedule is a function of elapsed time since power-on and LOOPS, so the
// trace can be segmented by its own features (cadence/plateau changes) with no
// clock alignment. elapsed_ms comes from the RTC clock, which keeps counting
// through the deep-sleep reboots of the ACTIVE/IDLE segments.
//
// Pure, host-testable (no ESP headers): see tests/power_test_test.cpp.

enum PowerTestSegment {
  PT_ACTIVE = 0,       // flowing/learning: deep sleep, 10 s reports, ULP full rate, OLED off, Wi-Fi off
  PT_IDLE = 1,         // low-power idle: deep sleep, 120 s reports, ULP gated (~20 Hz), OLED off, Wi-Fi off
  PT_CALIBRATION = 2,  // manual capture: CPU awake, OLED on, ULP full rate, 10 s reports, Wi-Fi off
  PT_DEV = 3,          // development: CPU awake, OLED on, Wi-Fi on, ULP full rate, 10 s reports
};

struct PowerTestConfig {
  PowerTestSegment segment;
  uint64_t cadence_us;  // deep-sleep report period (only meaningful when !stay_awake)
  uint32_t ulp_rate;    // ULP force_rate: 1 = full every wake, 2 = gated to the idle divider
  bool stay_awake;      // true: inhibit deep sleep (CPU runs continuously)
  bool oled;            // expected OLED panel state (follows collecting||development on the device)
  bool wifi;            // Wi-Fi radio on
  bool collecting;      // meter.collecting (calibration capture path)
  bool development;     // development_active
};

// Segment durations (ms). Tunable; chosen so each mode yields a clean average:
//   ACTIVE 120 s  -> 12 full 10 s report cycles.
//   IDLE   300 s  -> >=2 full 120 s cycles plus a long clean floor.
//   CALIB   90 s  -> steady awake plateau, ~9 reports.
//   DEV    180 s  -> Wi-Fi join transient (~10-20 s) then connected-idle.
// Total ~690 s (~11.5 min) per cycle; the schedule then wraps to ACTIVE.
static const uint32_t PT_ACTIVE_MS = 120000u;
static const uint32_t PT_IDLE_MS = 300000u;
static const uint32_t PT_CALIBRATION_MS = 90000u;
static const uint32_t PT_DEV_MS = 180000u;
static const uint64_t PT_CYCLE_MS =
    (uint64_t) PT_ACTIVE_MS + PT_IDLE_MS + PT_CALIBRATION_MS + PT_DEV_MS;

static const uint64_t PT_REPORT_US = 10000000ULL;       // 10 s
static const uint64_t PT_IDLE_REPORT_US = 120000000ULL;  // 120 s

// Current segment + its configuration for elapsed_ms since power-on. The
// schedule repeats with period PT_CYCLE_MS.
inline PowerTestConfig power_test_segment(uint64_t elapsed_ms) {
  const uint64_t t = elapsed_ms % PT_CYCLE_MS;
  PowerTestConfig c;
  if (t < (uint64_t) PT_ACTIVE_MS) {
    c.segment = PT_ACTIVE; c.cadence_us = PT_REPORT_US; c.ulp_rate = 1u;
    c.stay_awake = false; c.oled = false; c.wifi = false; c.collecting = false; c.development = false;
  } else if (t < (uint64_t) PT_ACTIVE_MS + PT_IDLE_MS) {
    c.segment = PT_IDLE; c.cadence_us = PT_IDLE_REPORT_US; c.ulp_rate = 2u;
    c.stay_awake = false; c.oled = false; c.wifi = false; c.collecting = false; c.development = false;
  } else if (t < (uint64_t) PT_ACTIVE_MS + PT_IDLE_MS + PT_CALIBRATION_MS) {
    c.segment = PT_CALIBRATION; c.cadence_us = PT_REPORT_US; c.ulp_rate = 1u;
    c.stay_awake = true; c.oled = true; c.wifi = false; c.collecting = true; c.development = false;
  } else {
    c.segment = PT_DEV; c.cadence_us = PT_REPORT_US; c.ulp_rate = 1u;
    c.stay_awake = true; c.oled = true; c.wifi = true; c.collecting = false; c.development = true;
  }
  return c;
}

// Milliseconds from elapsed_ms until the current segment ends. The deep-sleep
// segments clamp their sleep to this so a long IDLE sleep cannot overshoot the
// IDLE->CALIBRATION boundary and skip CALIBRATION (its 90 s is shorter than the
// 120 s idle cadence). The transition is then caught within one short sleep.
inline uint64_t power_test_ms_to_boundary(uint64_t elapsed_ms) {
  const uint64_t t = elapsed_ms % PT_CYCLE_MS;
  const uint64_t b1 = (uint64_t) PT_ACTIVE_MS;
  const uint64_t b2 = b1 + PT_IDLE_MS;
  const uint64_t b3 = b2 + PT_CALIBRATION_MS;
  const uint64_t end = (t < b1) ? b1 : (t < b2) ? b2 : (t < b3) ? b3 : PT_CYCLE_MS;
  return end - t;
}

inline const char *power_test_segment_name(PowerTestSegment s) {
  switch (s) {
    case PT_ACTIVE: return "ACTIVE";
    case PT_IDLE: return "IDLE";
    case PT_CALIBRATION: return "CALIBRATION";
    case PT_DEV: return "DEV";
  }
  return "?";
}
