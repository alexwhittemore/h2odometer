#pragma once
#include <stdint.h>
#include "phase_tracker.h"
#include "auto_cal.h"

#define MMC_TEMP_REQUEST 256u
#define MMC_TEMP_FAILED 257u

// Shared RTC memory (except the temperature mailbox): the ULP is the sole writer while running. CPU readers
// must retry if sequence is odd or changes. Configuration is only written when
// the ULP has stopped and its current I2C operation has completed.
typedef struct {
  uint32_t sequence;
  // wakes: every ULP run. attempts: runs that read a sample or hit an I2C error.
  uint32_t wakes, attempts, successes, last_error;
  uint32_t raw[3];
  UlpPhaseTracker tracker;
  int64_t forward_high_q16;
  // axis_a != axis_b (both 0..2) when a calibration is loaded into tracker.
  int32_t axis_a, axis_b, direction;
  uint32_t enabled;
  UlpAutoCal autocal;
  // Wake-on-flow. Before an idle sleep the CPU arms this with the turn count at
  // sleep time (wake_baseline_q16) and sets wake_enabled; the ULP then wakes the
  // main CPU early once the disc has moved ULP_WAKE_TURNS_Q16 from that baseline,
  // so a flow starting mid-idle-period is reported without waiting it out. The
  // ULP clears wake_enabled when it fires (one-shot); the CPU disarms it while
  // flowing so active flow cannot cause repeated early wakes.
  int64_t wake_baseline_q16;
  uint32_t wake_enabled;
  // Power-characterization build only (WATER_POWER_TEST): the CPU forces the
  // ULP measurement rate independent of calibration/movement, so each power
  // mode can be measured without real magnetic phenomena. 0 = normal adaptive
  // logic (the only value normal firmware ever writes), 1 = sample every wake
  // (full rate), 2 = gate to the idle divider. See ulp/meter_counter.c.
  uint32_t force_rate;
  // Independent aligned mailbox. CPU requests once per report, ULP replaces
  // the request with a raw T_OUT byte or a failure code after the transaction.
  uint32_t temperature;

} UlpCounterState;

static inline int ulp_counter_active_valid(const UlpCounterState *s) {
  return s->axis_a >= 0 && s->axis_a < 3 && s->axis_b >= 0 && s->axis_b < 3 && s->axis_a != s->axis_b;
}
