#pragma once
#include <stdint.h>
#include "phase_tracker.h"

// Shared RTC memory: the ULP is the sole writer while running. CPU readers
// must retry if sequence is odd or changes. Configuration is only written when
// the ULP has stopped and its current I2C operation has completed.
typedef struct {
  uint32_t sequence;
  // wakes: every ULP run. attempts: runs that read a sample or hit an I2C error.
  uint32_t wakes, attempts, successes, last_error;
  uint32_t raw[3];
  UlpPhaseTracker tracker;
  int64_t forward_high_q16;
  int32_t axis_a, axis_b, direction;
  uint32_t enabled;
} UlpCounterState;
