#pragma once
// Main-CPU side of the ULP meter counter used by sensor.yaml.
#include "esp_attr.h"
#include "esp_rtc_time.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_rom_sys.h"
#include "ulp_riscv.h"
#include "ulp_riscv_i2c.h"
#include "ulp_main.h"
#include "meter_algorithm.h"
#include "water_calibration.h"
#include "ulp_calibration.h"
#include "ulp_counter_snapshot.h"
#include "battery_filter.h"
#include <cstring>
#include <type_traits>

struct UlpRetainedMeter {
  uint32_t signature;
  uint32_t last_checkpoint_attempts;
  // Diagnostic sample-rate measurement, taken across deep sleep on the RTC clock.
  uint32_t rate_wakes;
  uint64_t rate_rtc_us;
  float measured_hz;
  // Report scheduling: keep reports ~REPORT_PERIOD apart regardless of how
  // long boot and the radio window take.
  uint64_t last_report_rtc_us, expected_wake_rtc_us;
  uint32_t report_latency_us;
  MeterCalibration calibration;
  double origin;
  // Automatic recalibration events already handled (ulp/auto_cal.h counters).
  uint32_t disturbances_seen, settles_seen;
  // Raw copy of `water`. WaterCalibration has default member values, so
  // storing it directly would give this struct a constructor, and C++ would
  // re-run it on every boot, including each wake from deep sleep.
  alignas(8) unsigned char water[sizeof(WaterCalibration)];
};
// RTC memory must not be touched by startup code, or deep sleep loses it.
static_assert(std::is_trivially_default_constructible<UlpRetainedMeter>::value, "RTC state must not be constructed at boot");
static_assert(std::is_trivially_default_constructible<BatteryFilter>::value, "RTC state must not be constructed at boot");
RTC_DATA_ATTR UlpRetainedMeter retained_meter;
// Cycle position at the last two reports (~10 s apart), to tell whether water
// is flowing when a meter reading arrives. NaN after a restart.
RTC_DATA_ATTR double report_cycles_last = NAN, report_cycles_previous = NAN;
RTC_DATA_ATTR uint64_t report_cycles_rtc_us = 0;
// Average flow since the previous report (gal/min); NaN until two reports.
RTC_DATA_ATTR float report_flow_gpm = NAN;
// More than this many cycles between reports counts as flowing (~0.07 gpm)
// for a mechanical reading (water.apply_reading). The report cadence uses the
// flow deadband instead (report_still).
static constexpr double FLOWING_CYCLES = 0.5;
inline void note_report_cycles(double cycles) {
  const uint64_t now = esp_rtc_get_time_us();
  report_flow_gpm = std::isfinite(report_cycles_last) && report_cycles_rtc_us
      ? float(flow_gallons_per_minute(cycles - report_cycles_last, water.direction, water.cubic_feet_per_cycle,
                                      double(now - report_cycles_rtc_us) / 1e6))
      : NAN;
  report_cycles_previous = report_cycles_last;
  report_cycles_last = cycles;
  report_cycles_rtc_us = now;
}
inline bool water_flowing(double cycles) {
  return std::isfinite(report_cycles_previous) && std::fabs(cycles - report_cycles_previous) > FLOWING_CYCLES;
}
// The disc moved less than the flow deadband between the last two reports, so
// the last report sent a flow of exactly 0 (flow_gallons_per_minute). Only
// then may the sensor drop to the long idle period: a stopping flow is always
// followed by one more 10 s report that shows 0, never a stale rate.
inline bool report_still() {
  return std::isfinite(report_cycles_previous) && std::isfinite(report_cycles_last) &&
         std::fabs(report_cycles_last - report_cycles_previous) < FLOW_DEADBAND_CYCLES;
}
// Battery samples survive deep sleep; reset on cold boot (see sensor.yaml).
RTC_DATA_ATTR BatteryFilter battery_filter;
// Milliseconds after boot before the battery divider is read.
static constexpr uint32_t BATTERY_SETTLE_MS = 100;
// Last magnetic calibration result, reported to the base on every wake until
// replaced. (The meter reading status is stored with the volume calibration.)
RTC_DATA_ATTR int calibration_status_rtc = 0;
// Bumped whenever UlpRetainedMeter's layout changes so stale RTC data is ignored.
static constexpr uint32_t ULP_METER_SIGNATURE = 0x6729ad8aU;

// Sampling is ~100 Hz: the ULP timer (sensor.yaml wakeup_period) counts only
// while the ULP is halted, so the spacing is that period plus the program's
// ~1.7 ms run time. The rate need not be exact; it is measured and reported.
// At ~22.5 nutations per gallon (Badger M40) and 25 gpm the disc turns ~9.4 Hz,
// leaving >10 samples per cycle; the phase tracker tolerates 25 cycles/s.

inline volatile UlpCounterState &ulp_meter_state() { return *(volatile UlpCounterState *)&ulp_counter; }

inline float mmc_temperature_c() {
  const uint32_t raw = ulp_meter_state().temperature;
  return raw <= 255 ? -75.0f + raw * (200.0f / 255.0f) : NAN;
}

static constexpr uint64_t REPORT_PERIOD_US = 10000000ULL;
// Adaptive reporting: when no water is flowing, report (and check for dev-mode /
// meter-reading commands in the reply) only this often instead of every
// REPORT_PERIOD_US. The ULP keeps counting through the longer sleep, so the
// total (and billed volume) stays correct no matter how long this is; only the
// report/command *latency* grows to this while idle. This period therefore sets
// three things at once, and is the single knob to retune:
//   * idle battery life,
//   * worst-case latency to enter development mode from the base, and
//   * worst-case latency to first-report a newly-started flow (then it switches
//     to REPORT_PERIOD_US / 10 s for as long as water keeps moving).
// Measured-anchored model (3 Ah LiPo, radio slept): avg_mA ~= 3.21 + 195.5/T_s,
// life_days ~= 2700 / (avg_mA * 24). So:
//     30 s -> ~9.7 mA, ~12 d      120 s -> ~4.8 mA, ~23 d
//     60 s -> ~6.5 mA, ~17 d      300 s -> ~3.9 mA, ~29 d (near the sensing floor)
// 120 s balances ~23 d of standby against a <=2 min dev-mode/new-flow lag. The
// deeper floor (the ~3.2 mA sensing baseline) is the next target and needs the
// ULP idle-sampling gate verified on the real meter (see analysis/).
static constexpr uint64_t IDLE_REPORT_PERIOD_US = 120000000ULL;
static constexpr uint64_t MIN_SLEEP_US = 500000ULL;
static constexpr uint32_t DEFAULT_REPORT_LATENCY_US = 500000U;

// Record that a report was just queued. After a timer wake, learn how long
// boot took (wake to report) so the next sleep can be shortened by that much.
inline void ulp_note_report(bool timer_wake) {
  const uint64_t now = esp_rtc_get_time_us();
  if (timer_wake && retained_meter.expected_wake_rtc_us && now > retained_meter.expected_wake_rtc_us) {
    const uint64_t latency = now - retained_meter.expected_wake_rtc_us;
    if (latency < 5000000ULL) retained_meter.report_latency_us = uint32_t(latency);
  }
  if (!retained_meter.report_latency_us) retained_meter.report_latency_us = DEFAULT_REPORT_LATENCY_US;
  retained_meter.last_report_rtc_us = now;
}

// Deep-sleep duration (ms) so that the next report lands period_us after the
// last one. Callers pass REPORT_PERIOD_US while flowing, IDLE_REPORT_PERIOD_US
// when idle.
inline uint32_t ulp_next_sleep_ms(uint64_t period_us) {
  const uint64_t now = esp_rtc_get_time_us();
  const uint64_t wake_at = retained_meter.last_report_rtc_us + period_us - retained_meter.report_latency_us;
  const uint64_t sleep_us = wake_at > now + MIN_SLEEP_US ? wake_at - now : MIN_SLEEP_US;
  const uint32_t sleep_ms = uint32_t(sleep_us / 1000ULL);
  retained_meter.expected_wake_rtc_us = now + uint64_t(sleep_ms) * 1000ULL;
  return sleep_ms;
}

// Begin a new rate-measurement window (cold boot).
inline void ulp_rate_reset(uint32_t wakes) {
  retained_meter.rate_wakes = wakes;
  retained_meter.rate_rtc_us = esp_rtc_get_time_us();
}

// Measure the actual sample rate over at least one whole report cycle of RTC
// time. Diagnostic only; returns true when a new value was taken.
inline bool ulp_rate_update(const UlpCounterSnapshot &s) {
  const uint64_t now = esp_rtc_get_time_us();
  const uint64_t elapsed = now - retained_meter.rate_rtc_us;
  const uint32_t wakes = s.wakes - retained_meter.rate_wakes;
  if (elapsed < 9000000ULL || wakes < 100) return false;
  retained_meter.measured_hz = float(double(wakes) * 1e6 / double(elapsed));
  ulp_rate_reset(s.wakes);
  return true;
}

// Stop scheduling before waiting for an in-flight sample; never modify shared
// calibration while the ULP can write it. A timeout must inhibit sleep.
inline bool ulp_pause_counter() {
  ulp_riscv_timer_stop();
  for (unsigned i = 0; i < 500; ++i) {
    if (!ulp_counter_busy) return true;
    esp_rom_delay_us(1000);
  }
  ulp_riscv_timer_resume();
  return false;
}

// Loads a calibration and counts with it (TRACKING), keeping the count.
inline bool ulp_configure_meter(const MeterCalibration &cal, int direction) {
  UlpPhaseTracker converted{};
  if (!meter_to_ulp_calibration(cal, converted)) return false;
  int32_t center[3], radius[3];
  const bool box = meter_to_ulp_box(cal, center, radius);
  if (!ulp_pause_counter()) return false;
  // The ULP is stopped, so plain (non-volatile) access is safe until resume.
  auto *s = (UlpCounterState *)&ulp_meter_state();
  s->enabled = 0;
  s->tracker.center_a = converted.center_a; s->tracker.center_b = converted.center_b;
  s->tracker.radius_a = converted.radius_a; s->tracker.radius_b = converted.radius_b;
  s->axis_a = cal.axis_a; s->axis_b = cal.axis_b;
  s->tracker.phase_valid = 0;
  s->direction = (direction == 1 || direction == -1) ? direction : 0;
  s->forward_high_q16 = s->tracker.turns_q16 * s->direction;
  if (box) ulp_ac_set_box(&s->autocal, center, radius);
  else s->autocal.box_valid = 0;
  ulp_ac_begin_tracking(&s->autocal, s->tracker.turns_q16, s->forward_high_q16);
  s->enabled = 1;
  __sync_synchronize();
  ulp_riscv_timer_resume();
  return true;
}

// No calibration yet: learn one from the first flow (ulp/auto_cal.h).
inline bool ulp_start_learning() {
  if (!ulp_pause_counter()) return false;
  auto *s = (UlpCounterState *)&ulp_meter_state();
  s->axis_a = s->axis_b = 0;
  s->direction = 0;
  s->autocal.box_valid = 0;
  ulp_ac_begin_learning(&s->autocal, s->tracker.turns_q16);
  s->enabled = 1;
  __sync_synchronize();
  ulp_riscv_timer_resume();
  return true;
}

inline bool ulp_learning() { return ulp_meter_state().autocal.mode == ULP_AC_LEARNING; }

inline bool ulp_set_direction(int direction) {
  if (!ulp_pause_counter()) return false;
  auto *s = (UlpCounterState *)&ulp_meter_state();
  s->direction = (direction == 1 || direction == -1) ? direction : 0;
  s->forward_high_q16 = s->tracker.turns_q16 * s->direction;
  // A later rollback restores the high-water mark matching its count.
  s->autocal.safe_forward_q16 = s->autocal.safe_turns_q16 * s->direction;
  __sync_synchronize();
  ulp_riscv_timer_resume();
  return true;
}

// Arm (idle sleep) or disarm (flowing) the ULP's wake-on-flow trigger. Armed,
// the ULP latches the current turn count and wakes the CPU once the disc has
// moved ULP_WAKE_TURNS_Q16 (ulp/meter_counter.c), so a flow starting mid-idle
// is reported promptly instead of up to IDLE_REPORT_PERIOD_US later. Pairs with
// esp_sleep_enable_ulp_wakeup() before deep sleep. Stops the ULP to write the
// 64-bit baseline atomically; a timeout leaves it disarmed (falls back to the
// timer wake).
inline bool ulp_set_wake_on_flow(bool enable) {
  if (!ulp_pause_counter()) return false;
  auto *s = (UlpCounterState *)&ulp_meter_state();
  if (enable) s->wake_baseline_q16 = s->tracker.turns_q16;
  s->wake_enabled = enable ? 1u : 0u;
  __sync_synchronize();
  ulp_riscv_timer_resume();
  return true;
}

inline bool ulp_sync_meter(UlpCounterSnapshot &sample) {
  if (!read_ulp_counter(ulp_meter_state(), sample)) return false;
  meter.signed_cycles = retained_meter.origin + double(sample.turns_q16) / 65536.0;
  // While relearning, counts are provisional and the total waits.
  if (sample.mode == ULP_AC_LEARNING) return true;
  if (water.direction == 1 || water.direction == -1) {
    const double max_cycle = retained_meter.origin +
        double(sample.forward_high_q16) * water.direction / 65536.0;
    water.observe(max_cycle);
  } else if (water.observe(meter.signed_cycles)) {
    // Forward direction just found: start the ULP's forward high-water mark.
    if (!ulp_set_direction(water.direction)) ESP_LOGE("lp", "ULP direction update failed");
  }
  return true;
}

// Automatic magnetic recalibration, run on each report (ulp/auto_cal.h).
enum AutoRecalEvent { AUTO_RECAL_NONE, AUTO_RECAL_DISTURBED, AUTO_RECAL_SETTLED, AUTO_RECAL_NEW, AUTO_RECAL_KEPT };

inline AutoRecalEvent ulp_auto_recal_service(const UlpCounterSnapshot &s) {
  if (s.disturbances != retained_meter.disturbances_seen) {
    // The ULP has already undone anything counted while the sensor was
    // handled; the total continues from the cycle where learning began.
    retained_meter.disturbances_seen = s.disturbances;
    retained_meter.settles_seen = s.settles;
    water.sensor_moved(retained_meter.origin + double(s.learn_start_q16) / 65536.0);
    report_cycles_last = NAN;  // no flow reading across the change
    return AUTO_RECAL_DISTURBED;
  }
  if (s.mode != ULP_AC_LEARNING) return AUTO_RECAL_NONE;
  if (!s.ready_mask) {
    if (s.settles == retained_meter.settles_seen) return AUTO_RECAL_NONE;
    retained_meter.settles_seen = s.settles;
    return AUTO_RECAL_SETTLED;
  }
  if (!ulp_pause_counter()) return AUTO_RECAL_NONE;  // retried next report
  auto *u = (UlpCounterState *)&ulp_meter_state();
  AutoRecalChoice choice{};
  if (u->autocal.mode != ULP_AC_LEARNING ||
      !auto_recal_choose(u->autocal, u->tracker, ulp_counter_active_valid(u), choice)) {
    ulp_riscv_timer_resume();
    return AUTO_RECAL_NONE;
  }
  if (!choice.keep_old) {
    u->tracker = choice.tracker;
    u->axis_a = choice.cal.axis_a;
    u->axis_b = choice.cal.axis_b;
    int32_t center[3], radius[3];
    if (meter_to_ulp_box(choice.cal, center, radius)) ulp_ac_set_box(&u->autocal, center, radius);
    else u->autocal.box_valid = 0;
  }
  // The volume calibration finds the forward direction again.
  u->direction = 0;
  u->forward_high_q16 = 0;
  ulp_ac_begin_tracking(&u->autocal, u->tracker.turns_q16, 0);
  const int64_t turns = u->tracker.turns_q16;
  retained_meter.settles_seen = u->autocal.settles;
  __sync_synchronize();
  ulp_riscv_timer_resume();
  if (!choice.keep_old) {
    meter.cal = choice.cal;
    meter.phase_valid = false;
  }
  meter.signed_cycles = retained_meter.origin + double(turns) / 65536.0;
  report_cycles_last = NAN;
  return choice.keep_old ? AUTO_RECAL_KEPT : AUTO_RECAL_NEW;
}

inline void ulp_save_retained_meter() {
  retained_meter.calibration = meter.cal;
  std::memcpy(retained_meter.water, &water, sizeof water);
  retained_meter.signature = ULP_METER_SIGNATURE;
}

inline void ulp_restore_retained_meter() {
  meter.cal = retained_meter.calibration;
  std::memcpy(&water, retained_meter.water, sizeof water);
}

// A single NVS blob keeps the calibration, count and water high-water mark
// from different flash generations from being combined after power loss.
#include "nvs.h"
#include <cstddef>
#include <cstring>
// Version 1 (firmware 0.1.x) is still read and migrated.
struct UlpCheckpointV1 {
  uint32_t version;
  MeterCalibration calibration;
  double cycles, water_total, water_factor, water_high;
  int32_t direction;
  uint32_t water_valid;
  uint32_t checksum;
};
// Version 2 (firmware 0.2.0 to 0.3.x) is still read and migrated.
struct UlpCheckpointV2 {
  uint32_t version;
  MeterCalibration calibration;
  double cycles;
  WaterCalibrationV2 water;
  uint32_t checksum;
};
struct UlpCheckpoint {
  uint32_t version;
  MeterCalibration calibration;
  double cycles;
  WaterCalibration water;
  uint32_t checksum;
};
static constexpr uint32_t ULP_CHECKPOINT_VERSION = 3;
inline bool water_checkpoint_plausible(double cycles, double factor, double total, double high, int32_t direction) {
  return std::isfinite(cycles) && factor > 0 && std::isfinite(total) && std::isfinite(high) &&
         direction >= -1 && direction <= 1;
}
template <typename T> inline uint32_t ulp_checkpoint_hash(const T &v) {
  auto *p = reinterpret_cast<const uint8_t *>(&v);
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < offsetof(T, checksum); ++i) h = (h ^ p[i]) * 16777619u;
  return h;
}
inline bool ulp_checkpoint_write() {
  UlpCheckpoint v;
  std::memset(&v, 0, sizeof v);  // deterministic padding for the checksum
  v.version = ULP_CHECKPOINT_VERSION; v.calibration = meter.cal; v.cycles = meter.signed_cycles;
  v.water = water;
  v.checksum = ulp_checkpoint_hash(v);
  nvs_handle_t handle;
  if (nvs_open("water_lp", NVS_READWRITE, &handle) != ESP_OK) return false;
  esp_err_t e = nvs_set_blob(handle, "checkpoint", &v, sizeof(v));
  if (e == ESP_OK) e = nvs_commit(handle);
  nvs_close(handle);
  return e == ESP_OK;
}
// Return 1 for a valid snapshot, 0 for no prior snapshot, -1 for corruption
// or storage failure. Never silently combine a broken snapshot with legacy data.
inline int ulp_checkpoint_load() {
  nvs_handle_t handle;
  esp_err_t open_result = nvs_open("water_lp", NVS_READONLY, &handle);
  if (open_result == ESP_ERR_NVS_NOT_FOUND) return 0;
  if (open_result != ESP_OK) return -1;
  alignas(8) uint8_t blob[sizeof(UlpCheckpoint) + sizeof(UlpCheckpointV2) + sizeof(UlpCheckpointV1)] = {};
  size_t len = sizeof blob;
  esp_err_t e = nvs_get_blob(handle, "checkpoint", blob, &len);
  nvs_close(handle);
  if (e == ESP_ERR_NVS_NOT_FOUND) return 0;
  if (e != ESP_OK) return -1;
  uint32_t version = 0;
  if (len >= sizeof version) std::memcpy(&version, blob, sizeof version);
  if (len == sizeof(UlpCheckpoint) && version == ULP_CHECKPOINT_VERSION) {
    UlpCheckpoint v;
    std::memcpy(&v, blob, sizeof v);
    const WaterCalibration &w = v.water;
    if (v.checksum != ulp_checkpoint_hash(v) ||
        !water_checkpoint_plausible(v.cycles, w.cubic_feet_per_cycle, w.water_cubic_feet, w.high_water_cycle, w.direction) ||
        !std::isfinite(w.carried_volume) || !std::isfinite(w.carried_cycles)) return -1;
    meter.cal = v.calibration; meter.signed_cycles = v.cycles;
    water = w;
    return 1;
  }
  if (len == sizeof(UlpCheckpointV2) && version == 2) {
    UlpCheckpointV2 v;
    std::memcpy(&v, blob, sizeof v);
    const WaterCalibrationV2 &w = v.water;
    if (v.checksum != ulp_checkpoint_hash(v) ||
        !water_checkpoint_plausible(v.cycles, w.cubic_feet_per_cycle, w.water_cubic_feet, w.high_water_cycle, w.direction)) return -1;
    meter.cal = v.calibration; meter.signed_cycles = v.cycles;
    water.migrate(w);
    ESP_LOGI("lp", "Migrated version 2 checkpoint");
    return 1;
  }
  if (len == sizeof(UlpCheckpointV1) && version == 1) {
    UlpCheckpointV1 v;
    std::memcpy(&v, blob, sizeof v);
    if (v.checksum != ulp_checkpoint_hash(v) || !std::isfinite(v.cycles) || !std::isfinite(v.water_total) ||
        !std::isfinite(v.water_factor) || !std::isfinite(v.water_high) ||
        (v.water_valid && (v.direction != 1 && v.direction != -1))) return -1;
    meter.cal = v.calibration; meter.signed_cycles = v.cycles;
    water.migrate(v.water_factor, v.water_total, v.water_high, v.direction, v.water_valid != 0);
    ESP_LOGI("lp", "Migrated version 1 checkpoint");
    return 1;
  }
  return -1;
}
