#pragma once
// Main-CPU side of the ULP meter counter used by sensor.yaml.
#include "esp_attr.h"
#include "esp_rtc_time.h"
#include "esp_sleep.h"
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
// More than this many cycles between reports counts as flowing (~0.07 gpm).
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
// Battery samples survive deep sleep; reset on cold boot (see sensor.yaml).
RTC_DATA_ATTR BatteryFilter battery_filter;
// Reports until the firmware version is sent again; 0 after a restart.
RTC_DATA_ATTR uint8_t version_report_countdown = 0;
// Milliseconds after boot before the battery divider is read.
static constexpr uint32_t BATTERY_SETTLE_MS = 100;
// Last magnetic calibration result, reported to the base on every wake until
// replaced. (The meter reading status is stored with the volume calibration.)
RTC_DATA_ATTR int calibration_status_rtc = 0;
// Bumped whenever UlpRetainedMeter's layout changes so stale RTC data is ignored.
static constexpr uint32_t ULP_METER_SIGNATURE = 0x6729ad89U;

// Sampling is ~100 Hz: the ULP timer (sensor.yaml wakeup_period) counts only
// while the ULP is halted, so the spacing is that period plus the program's
// ~1.7 ms run time. The rate need not be exact; it is measured and reported.
// At ~22.5 nutations per gallon (Badger M40) and 25 gpm the disc turns ~9.4 Hz,
// leaving >10 samples per cycle; the phase tracker tolerates 25 cycles/s.

inline volatile UlpCounterState &ulp_meter_state() { return *(volatile UlpCounterState *)&ulp_counter; }

static constexpr uint64_t REPORT_PERIOD_US = 10000000ULL;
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

// Deep-sleep duration (ms) so that the next report lands REPORT_PERIOD_US
// after the last one.
inline uint32_t ulp_next_sleep_ms() {
  const uint64_t now = esp_rtc_get_time_us();
  const uint64_t wake_at = retained_meter.last_report_rtc_us + REPORT_PERIOD_US - retained_meter.report_latency_us;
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

inline bool ulp_configure_meter(const MeterCalibration &cal, int direction) {
  UlpPhaseTracker converted{};
  if (!meter_to_ulp_calibration(cal, converted)) return false;
  if (!ulp_pause_counter()) return false;
  auto &s = ulp_meter_state();
  s.enabled = 0;
  s.tracker.center_a = converted.center_a; s.tracker.center_b = converted.center_b;
  s.tracker.radius_a = converted.radius_a; s.tracker.radius_b = converted.radius_b;
  s.axis_a = cal.axis_a; s.axis_b = cal.axis_b;
  s.tracker.phase_valid = 0;
  s.direction = (direction == 1 || direction == -1) ? direction : 0;
  s.forward_high_q16 = s.tracker.turns_q16 * s.direction;
  s.enabled = 1;
  __sync_synchronize();
  ulp_riscv_timer_resume();
  return true;
}

inline bool ulp_set_direction(int direction) {
  if (!ulp_pause_counter()) return false;
  auto &s = ulp_meter_state();
  s.direction = (direction == 1 || direction == -1) ? direction : 0;
  s.forward_high_q16 = s.tracker.turns_q16 * s.direction;
  __sync_synchronize();
  ulp_riscv_timer_resume();
  return true;
}

inline bool ulp_sync_meter(UlpCounterSnapshot &sample) {
  if (!read_ulp_counter(ulp_meter_state(), sample)) return false;
  meter.signed_cycles = retained_meter.origin + double(sample.turns_q16) / 65536.0;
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
struct UlpCheckpoint {
  uint32_t version;
  MeterCalibration calibration;
  double cycles;
  WaterCalibration water;
  uint32_t checksum;
};
template <typename T> inline uint32_t ulp_checkpoint_hash(const T &v) {
  auto *p = reinterpret_cast<const uint8_t *>(&v);
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < offsetof(T, checksum); ++i) h = (h ^ p[i]) * 16777619u;
  return h;
}
inline bool ulp_checkpoint_write() {
  UlpCheckpoint v;
  std::memset(&v, 0, sizeof v);  // deterministic padding for the checksum
  v.version = 2; v.calibration = meter.cal; v.cycles = meter.signed_cycles;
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
  alignas(8) uint8_t blob[sizeof(UlpCheckpoint) > sizeof(UlpCheckpointV1) ? sizeof(UlpCheckpoint) : sizeof(UlpCheckpointV1)] = {};
  size_t len = sizeof blob;
  esp_err_t e = nvs_get_blob(handle, "checkpoint", blob, &len);
  nvs_close(handle);
  if (e == ESP_ERR_NVS_NOT_FOUND) return 0;
  if (e != ESP_OK) return -1;
  uint32_t version = 0;
  if (len >= sizeof version) std::memcpy(&version, blob, sizeof version);
  if (len == sizeof(UlpCheckpoint) && version == 2) {
    UlpCheckpoint v;
    std::memcpy(&v, blob, sizeof v);
    const WaterCalibration &w = v.water;
    if (v.checksum != ulp_checkpoint_hash(v) || !std::isfinite(v.cycles) ||
        !(w.cubic_feet_per_cycle > 0) || !std::isfinite(w.water_cubic_feet) ||
        !std::isfinite(w.high_water_cycle) || (w.direction < -1 || w.direction > 1)) return -1;
    meter.cal = v.calibration; meter.signed_cycles = v.cycles;
    water = w;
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
