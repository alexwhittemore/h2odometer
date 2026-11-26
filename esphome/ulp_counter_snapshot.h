#pragma once
#if __has_include("ulp/shared_counter.h")
#include "ulp/shared_counter.h"
#else
#include "shared_counter.h"
#endif

struct UlpCounterSnapshot {
  uint32_t wakes, attempts, successes, last_error, raw[3], rejected;
  int64_t turns_q16, forward_high_q16;
  // Automatic recalibration (ulp/auto_cal.h).
  uint32_t mode, disturbances, settles, ready_mask;
  int64_t learn_start_q16;
};

// The ULP's update (soft 64-bit math at RTC clock speed) can take hundreds of
// microseconds, so retry for up to ~5 ms. Bounded so a stalled ULP cannot block
// the main CPU; callers must treat failure as transient.
#ifndef ULP_SNAPSHOT_WAIT
#if __has_include("esp_rom_sys.h")
#include "esp_rom_sys.h"
#define ULP_SNAPSHOT_WAIT() esp_rom_delay_us(10)
#else
#define ULP_SNAPSHOT_WAIT() ((void)0)
#endif
#endif
inline bool read_ulp_counter(volatile const UlpCounterState &shared, UlpCounterSnapshot &out) {
  for (unsigned i = 0; i < 500; ++i) {
    if (i) ULP_SNAPSHOT_WAIT();
    const uint32_t before = shared.sequence;
    if (before & 1U) continue;
    __sync_synchronize();
    UlpCounterSnapshot next{};
    next.wakes = shared.wakes;
    next.attempts = shared.attempts;
    next.successes = shared.successes;
    next.last_error = shared.last_error;
    for (int j = 0; j < 3; ++j) next.raw[j] = shared.raw[j];
    next.rejected = shared.tracker.rejected;
    next.turns_q16 = shared.tracker.turns_q16;
    next.forward_high_q16 = shared.forward_high_q16;
    next.mode = shared.autocal.mode;
    next.disturbances = shared.autocal.disturbances;
    next.settles = shared.autocal.settles;
    next.ready_mask = shared.autocal.ready_mask;
    next.learn_start_q16 = shared.autocal.learn_start_q16;
    __sync_synchronize();
    const uint32_t after = shared.sequence;
    if (before == after && !(after & 1U)) { out = next; return true; }
  }
  return false;
}
