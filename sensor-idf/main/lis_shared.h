#pragma once
#include "../../esphome/ulp/auto_cal.h"

// Aligned RTC state. The main CPU takes the bus only under the pause handshake.
typedef struct {
  uint32_t paused, busy, continuous, idle, wakes, samples, errors, quiet, clipped;
  uint32_t settling, discard;
  int32_t anchor[3], last[3], direction;
  int64_t high;
  int32_t valid, axis_a, axis_b;
  UlpPhaseTracker phase;
  UlpAutoCal learning;
  // Cover a full radio timeout during development without blocking the ULP.
  int16_t history[64][3];
} LisShared;
