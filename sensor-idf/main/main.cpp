// H2ODometer sensor firmware (ESP-IDF, non-ESPHome).
//
// One wake = one metering report. The ULP RISC-V coprocessor samples the
// MMC5983MA and counts disc rotations continuously (including through deep
// sleep); on each wake the main CPU reads the ULP's count, services automatic
// magnetic recalibration, measures the battery, sends a compact H2 report over
// LoRa, listens briefly for the base's packed reply (meter readings / commands),
// then re-arms the ULP and deep-sleeps until the next report.
//
// The metering brain is reused verbatim from the ESPHome firmware's portable
// headers (../../esphome): the ULP program (ulp/meter_counter.c, embedded by
// CMake), its CPU-side driver (ulp_runtime.h), the phase/turn tracker, the
// automatic magnetic recalibration, the volume calibration from mechanical
// readings (water_calibration.h) and the compact wire protocol
// (lora_protocol.h). This file is only the glue: boot, report, reply, sleep.
//
// Development mode (a numbered request from the base) is ported too: the sensor
// stops deep-sleeping, brings up Wi-Fi (STA, or a "WaterSensor" SoftAP if the
// network is out of range), shows the firmware/field/battery/IP on the OLED and
// serves a web page + native OTA upload, reporting every 10 s until the base
// turns the request off or a 30-minute idle timeout fires. A numbered relearn request starts
// the same ULP learning path used on first installation.

#include <cmath>
#include <cstring>

#include "driver/gpio.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "die_temperature.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "ulp_common.h"
#include "soc/rtc_cntl_reg.h"
#include "ulp_riscv.h"
#include "ulp_riscv_i2c.h"

// Portable metering core shared with the ESPHome base (../../esphome on the
// include path). ulp_runtime.h pulls in meter_algorithm.h, water_calibration.h,
// ulp_calibration.h, ulp_counter_snapshot.h and battery_filter.h, and defines
// the RTC-retained state (retained_meter, battery_filter, the report-cadence
// bookkeeping) plus the ULP driver helpers used below.
#include "ulp_runtime.h"
#include "sensor_mode.h"
#include "firmware_version.h"
#include "development_request.h"
#include "lora_protocol.h"

#include "sx1262.h"

// Development mode (gated on a request from the base).
#include "dev_hooks.h"
#include "ota_http.h"
#include "ssd1306.h"
#include "wifi_dev.h"

static const char *TAG = "h2o";

// ---------------------------------------------------------------------------
// Identity / configuration
// ---------------------------------------------------------------------------
#define SENSOR_ID 0x0001u
#ifndef FW_VERSION
#define FW_VERSION "0.5.4"  // ESP-IDF sensor line
#endif
#ifndef FW_COMMIT
#define FW_COMMIT "unknown"  // TODO: inject the git short hash at build time
#endif

// Pins (match the ESPHome sensor.yaml map).
#define PIN_VEXT GPIO_NUM_36      // Vext enable (active low via output inverted)
#define PIN_BATT_EN GPIO_NUM_37   // battery divider enable
#define PIN_ULP_SDA GPIO_NUM_3    // RTC-I2C to the MMC5983MA
#define PIN_ULP_SCL GPIO_NUM_2
#define MMC_I2C_ADDR 0x30u
#define ULP_WAKEUP_PERIOD_US 8300u  // + ~1.7 ms run time ~= 10 ms (100 Hz)

// Battery divider: 4.9:1 (as measured for the ESPHome build). GPIO1 = ADC1_CH0.
#define BATT_DIVIDER 4.9f
#define BATT_ADC_UNIT ADC_UNIT_1
#define BATT_ADC_CHANNEL ADC_CHANNEL_0

// LoRa reply listen window after transmitting a report. The base answers almost
// immediately (a ~0.15 s TX at SF8/500 kHz plus its ~100 ms turnaround).
#define REPLY_LISTEN_MS 1500u

// Development mode: stay awake and report every 10 s; end after this idle
// timeout (matches the ESPHome 1800000 ms), reset by a fresh request or OTA
// activity.
#define DEV_TIMEOUT_MS 1800000u
#define DEV_REPORT_MS 10000u

// ULP program binary, embedded by ulp_embed_binary(ulp_main ...) in CMakeLists.
extern const uint8_t ulp_main_bin_start[] asm("_binary_ulp_main_bin_start");
extern const uint8_t ulp_main_bin_end[] asm("_binary_ulp_main_bin_end");

// CPU-side "ULP loaded and running" flag (an ESPHome global in the original).
bool ulp_ready = false;

// Report sequence number; wraps. Survives deep sleep.
RTC_DATA_ATTR static uint16_t s_seq;
#ifdef H2O_POWER_TEST
// One OTA-only bench pass. A reset outside timer sleep exits to the original slot.
RTC_DATA_ATTR static unsigned bench_step;
static constexpr unsigned MISS_START = 4, IDLE_START = 7, DEV_START = 10;
static void finish_bench() {
  if (esp_ota_check_rollback_is_possible()) {
    ESP_ERROR_CHECK(esp_ota_mark_app_invalid_rollback_and_reboot());
  }
  // A serial-installed app0 may lack an OTA selection record. The other
  // slot in this two-slot layout still holds the original, verified on set.
  const auto *original = esp_ota_get_next_update_partition(nullptr);
  ESP_ERROR_CHECK(esp_ota_set_boot_partition(original));
  esp_restart();
}
#endif
// Set when a mechanical reading was just applied, so the next sleep uses the
// short cadence and the acknowledgement reaches the base promptly.
static bool s_applied_reading = false;

// --- Development-mode state (set only while a dev session is running) ---
static bool s_dev_active = false;      // in a development session right now
static bool s_dev_wifi = false;        // joined the configured network (vs SoftAP)
static uint32_t s_dev_ip = 0;          // IPv4 as (a<<24)|(b<<16)|(c<<8)|d, 0 = none
static bool s_dev_just_ended = false;  // a dev session ended this wake -> take one short sleep
// Last activity (request start / OTA progress), used for the idle timeout.
// volatile: the HTTP server task writes it via dev_ota_activity().
static volatile uint32_t s_dev_last_activity = 0;
// The dev request id carried by the most recent reply (0 = none/off).
static uint16_t s_last_reply_dev = 0;
static bool s_last_reply_valid = false;

static inline uint32_t now_ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

// dev_hooks.h: the HTTP/OTA server calls these back into the firmware.
extern "C" void dev_ota_activity(void) { s_dev_last_activity = now_ms(); }
extern "C" void dev_ota_before_reboot(void) {
  if (ulp_ready) ulp_pause_counter();
  UlpCounterSnapshot s{};
  if (ulp_ready && ulp_sync_meter(s) && ulp_checkpoint_write())
    ESP_LOGI(TAG, "Checkpoint saved before OTA reboot");
  else
    ESP_LOGE(TAG, "Checkpoint before OTA reboot failed");
}

// ---------------------------------------------------------------------------
// ULP load / run
// ---------------------------------------------------------------------------
static bool ulp_load_and_run() {
  const esp_err_t loaded =
      ulp_riscv_load_binary(ulp_main_bin_start, (size_t)(ulp_main_bin_end - ulp_main_bin_start));
  if (loaded != ESP_OK) {
    ESP_LOGE(TAG, "ULP load failed: %s", esp_err_to_name(loaded));
    return false;
  }
  ulp_set_wakeup_period(0, ULP_WAKEUP_PERIOD_US);
  const esp_err_t ran = ulp_riscv_run();
  if (ran != ESP_OK) {
    ESP_LOGE(TAG, "ULP run failed: %s", esp_err_to_name(ran));
    return false;
  }
  return true;
}

// Cold-boot bring-up of the ULP + magnetometer bus, mirroring the ESPHome
// sensor.yaml on_boot path. Loads the stored calibration (or starts learning).
static void cold_boot_init() {
  int checkpoint_status = ulp_checkpoint_load();
  if (checkpoint_status > 0)
    ESP_LOGI(TAG, "Restored atomic checkpoint: cal_valid=%d total=%.3f ft3", meter.cal.valid,
             water.water_cubic_feet);
  if (checkpoint_status < 0) {
    meter.cal.valid = false;
    water = WaterCalibration{};
    ESP_LOGE(TAG, "Checkpoint unavailable or corrupt; recalibration required");
  }
  // Counts since the last checkpoint are lost on a cold boot: no calibration
  // span may cross it. (A software reset, e.g. an OTA, keeps the span.)
  if (checkpoint_status > 0 && esp_reset_reason() != ESP_RST_SW) water.count_gap();

  retained_meter.last_checkpoint_attempts = 0;
  retained_meter.disturbances_seen = 0;
  retained_meter.settles_seen = 0;
  retained_meter.origin = meter.signed_cycles;
  retained_meter.signature = 0;
  retained_meter.measured_hz = NAN;
  retained_meter.last_report_rtc_us = 0;
  retained_meter.expected_wake_rtc_us = 0;
  retained_meter.report_latency_us = DEFAULT_REPORT_LATENCY_US;
  battery_filter.reset();

  // Software resets can leave the previous ULP running from RTC memory.
  // Quiesce it before replacing the program and reconfiguring its bus.
  ulp_riscv_timer_stop();
  vTaskDelay(pdMS_TO_TICKS(20));
  ulp_riscv_reset();
  esp_rom_delay_us(30);
  REG_CLR_BIT(RTC_CNTL_COCPU_DISABLE_REG, RTC_CNTL_DISABLE_RTC_CPU);
  ulp_riscv_i2c_cfg_t cfg = ULP_RISCV_I2C_DEFAULT_CONFIG();
  cfg.i2c_pin_cfg.sda_io_num = PIN_ULP_SDA;
  cfg.i2c_pin_cfg.scl_io_num = PIN_ULP_SCL;
  if (ulp_riscv_i2c_master_init(&cfg) != ESP_OK) {
    ESP_LOGE(TAG, "RTC-I2C init failed");
    return;
  }
  ulp_riscv_i2c_master_set_slave_addr(MMC_I2C_ADDR);
  if (!ulp_load_and_run()) return;
  vTaskDelay(pdMS_TO_TICKS(150));
  if (ulp_meter_state().successes < 3) {
    ESP_LOGE(TAG, "No usable samples after ULP startup");
    return;
  }
  ulp_ready = true;
  ulp_rate_reset(0);
  if (meter.cal.valid) {
    if (!ulp_configure_meter(meter.cal, water.direction)) {
      ulp_ready = false;
      ESP_LOGE(TAG, "ULP calibration load failed at boot");
    }
  } else {
    // No calibration yet: learn one from the first flow (ulp/auto_cal.h).
    if (ulp_start_learning())
      calibration_status_rtc = 4;
    else {
      ulp_ready = false;
      ESP_LOGE(TAG, "ULP learning start failed at boot");
    }
  }
}

// ---------------------------------------------------------------------------
// Battery
// ---------------------------------------------------------------------------
static float battery_percent(float v) {
  if (!std::isfinite(v) || v < 2.0f || v > 4.5f) return NAN;
  const float volts[] = {3.3f, 3.5f, 3.6f, 3.7f, 3.75f, 3.8f, 3.85f, 3.9f, 4.0f, 4.1f, 4.2f};
  const float pct[] = {0, 5, 10, 20, 30, 40, 50, 60, 75, 90, 100};
  if (v <= volts[0]) return 0.0f;
  for (int i = 1; i < 11; i++)
    if (v < volts[i]) return pct[i - 1] + (pct[i] - pct[i - 1]) * (v - volts[i - 1]) / (volts[i] - volts[i - 1]);
  return 100.0f;
}

// Median of three quick divider reads this wake, scaled by the divider ratio.
// Returns NaN if the ADC could not be set up.
static float read_battery_volts() {
  adc_oneshot_unit_handle_t unit = nullptr;
  adc_oneshot_unit_init_cfg_t unit_cfg = {};
  unit_cfg.unit_id = BATT_ADC_UNIT;
  if (adc_oneshot_new_unit(&unit_cfg, &unit) != ESP_OK) return NAN;
  adc_oneshot_chan_cfg_t chan_cfg = {};
  chan_cfg.atten = ADC_ATTEN_DB_12;
  chan_cfg.bitwidth = ADC_BITWIDTH_DEFAULT;
  adc_oneshot_config_channel(unit, BATT_ADC_CHANNEL, &chan_cfg);

  adc_cali_handle_t cali = nullptr;
  adc_cali_curve_fitting_config_t cali_cfg = {};
  cali_cfg.unit_id = BATT_ADC_UNIT;
  cali_cfg.chan = BATT_ADC_CHANNEL;
  cali_cfg.atten = ADC_ATTEN_DB_12;
  cali_cfg.bitwidth = ADC_BITWIDTH_DEFAULT;
  const bool have_cali = adc_cali_create_scheme_curve_fitting(&cali_cfg, &cali) == ESP_OK;

  auto read_once = [&]() -> float {
    int raw = 0;
    if (adc_oneshot_read(unit, BATT_ADC_CHANNEL, &raw) != ESP_OK) return NAN;
    int mv = 0;
    if (have_cali && adc_cali_raw_to_voltage(cali, raw, &mv) == ESP_OK) return mv / 1000.0f;
    // Fallback without calibration: 12 bit over the 12 dB (~3.1 V) full scale.
    return raw / 4095.0f * 3.1f;
  };
  const float a = read_once(), b = read_once(), c = read_once();

  if (have_cali) adc_cali_delete_scheme_curve_fitting(cali);
  adc_oneshot_del_unit(unit);
  return median_of_3(a, b, c) * BATT_DIVIDER;
}

// ---------------------------------------------------------------------------
// Persisting calibration (mirrors the ESPHome save_calibration script)
// ---------------------------------------------------------------------------
static void persist_calibration() {
#ifdef H2O_POWER_TEST
  return;
#endif
  if (!ulp_checkpoint_write()) ESP_LOGE(TAG, "Calibration checkpoint failed");
  ulp_save_retained_meter();
}

// ---------------------------------------------------------------------------
// Report
// ---------------------------------------------------------------------------
static int clamp_status_u8(int code) {
  // The wire carries status codes as a u8; the few negative codes (INVALID,
  // capture failures -- only reachable through the not-yet-ported manual
  // capture) report as "unknown" for now. TODO: widen the protocol if the
  // negative statuses are needed end to end.
  return (code >= 0 && code <= 254) ? code : H2O_U8_NONE;
}

// Fills a report from the current meter / water / battery state. `sample` is the
// latest ULP snapshot (valid when `have_sample`). Returns the extension mask to
// pack: always DIAG|FW|CAL, plus DEV while a development session is active or a
// development request has just timed out (so the base can clear its switch).
static uint16_t build_report(H2oReport *r, const UlpCounterSnapshot &sample, bool have_sample) {
  memset(r, 0, sizeof(*r));
  r->sensor_id = SENSOR_ID;
  r->seq = s_seq++;

  const bool learning = ulp_learning() || !meter.cal.valid;
  const bool idle = report_still() && meter.cal.valid && !ulp_learning();
  r->mode = (uint8_t)sensor_mode(s_dev_active, s_dev_wifi, /*capturing=*/false, learning, idle);

  const int cal_code = (calibration_status_rtc == 0 && meter.cal.valid) ? 2 : calibration_status_rtc;
  r->cal_status = (uint8_t)clamp_status_u8(cal_code);
  r->reading_status = (uint8_t)clamp_status_u8(water.status);

  const float v = battery_filter.reported;
  r->battery_mv = std::isfinite(v) ? (uint16_t)lroundf(v * 1000.0f) : H2O_U16_NONE;
  const float pct = battery_percent(v);
  r->battery_pct = std::isfinite(pct) ? (uint8_t)lroundf(pct) : H2O_U8_NONE;

  r->total_mcf = water.valid ? (int64_t)llround(water.water_cubic_feet * 1000.0) : H2O_I64_NONE;
  r->flow_mgpm = (meter.cal.valid && std::isfinite(report_flow_gpm))
                     ? (int32_t)lround((double)report_flow_gpm * 1000.0)
                     : H2O_I32_NONE;
  r->reading_ack = (uint16_t)water.last_request;

  // EXT_DIAG
  r->cycles = meter.cal.valid ? (float)meter.signed_cycles : h2o_f32_none();
  r->sample_hz_x10 = (retained_meter.measured_hz > 0) ? (uint16_t)lroundf(retained_meter.measured_hz * 10.0f)
                                                       : H2O_U16_NONE;
  r->cal_samples = (uint16_t)meter.samples;
  r->ulp_health = (have_sample && sample.successes > 0) ? 1u : 0u;
  r->ulp_rejected = have_sample ? sample.rejected : 0u;
  r->ulp_errors = have_sample ? (sample.attempts - sample.successes) : 0u;

  // EXT_FW
  r->fw_version = (uint32_t)firmware_version_code(FW_VERSION);
  float fh = NAN, fl = NAN;
  if (firmware_commit_encode(FW_COMMIT, fh, fl)) {
    const uint32_t commit28 = ((uint32_t)fh << 12) | ((uint32_t)fl & 0xFFFu);
    const uint32_t dirty = ((uint32_t)fl & 0x1000u) ? 1u : 0u;
    r->fw_commit = (commit28 & 0x0FFFFFFFu) | (dirty << 28);
  } else {
    r->fw_commit = 0;
  }

  // EXT_CAL
  r->cf_per_cycle = (float)water.cubic_feet_per_cycle;

  // EXT_DEV: the Wi-Fi address while on Wi-Fi in development mode, and the id of
  // a development request that ended by timing out (so the base clears its
  // switch). Sent while in a session or while a timed-out id is still pending.
  uint16_t mask = H2O_X_DIAG | H2O_X_FW | H2O_X_CAL | H2O_X_TEMP;
  r->die_x10 = die_temperature_x10();
  const float mag_c = ulp_ready ? mmc_temperature_c() : NAN;
  r->temperature_x10 = std::isfinite(mag_c) ? int16_t(lroundf(mag_c * 10)) : INT16_MIN;
  if (s_dev_active || development_timed_out_rtc) {
    r->ip = (s_dev_active && s_dev_wifi) ? s_dev_ip : 0;
    r->dev_timeout_id = (uint16_t)development_timed_out_rtc;
    mask |= H2O_X_DEV;
  }
  return mask;
}

// ---------------------------------------------------------------------------
// Reply handling (base -> sensor): apply a mechanical meter reading, and log
// commands that need peripherals not ported yet. The development request
// (reply.dev_req_id) is acted on by the caller via s_last_reply_dev, not here.
// ---------------------------------------------------------------------------
static void service_calibration(const UlpCounterSnapshot &sample) {
  switch (ulp_auto_recal_service(sample)) {
    case AUTO_RECAL_DISTURBED:
      ESP_LOGW(TAG, "Magnetic field left the calibrated loop: sensor disturbed; counting paused");
      calibration_status_rtc = 3;
      persist_calibration();
      break;
    case AUTO_RECAL_SETTLED:
      ESP_LOGI(TAG, "Field settled; waiting for water to relearn");
      if (calibration_status_rtc == 3) calibration_status_rtc = 4;
      break;
    case AUTO_RECAL_NEW:
      ESP_LOGI(TAG, "Relearned magnetic calibration: axes %d/%d", meter.cal.axis_a, meter.cal.axis_b);
      calibration_status_rtc = 5;
      persist_calibration();
      break;
    case AUTO_RECAL_KEPT:
      ESP_LOGI(TAG, "Disturbance over; previous magnetic calibration still fits");
      calibration_status_rtc = 6;
      persist_calibration();
      break;
    default:
      break;
  }
}

[[maybe_unused]] static void handle_reply(const H2oReply &reply) {
  if (reply.flags & H2O_REPLY_CALIBRATE)
    ESP_LOGW(TAG, "manual calibration capture requested but not ported (auto-cal runs from flow)");

  if (reply.reading_req_id < 1 || reply.reading_req_id == (uint16_t)water.last_request) return;

  UlpCounterSnapshot s{};
  if (!ulp_ready || !ulp_sync_meter(s) || !s.successes) {
    ESP_LOGW(TAG, "reading %u deferred: ULP busy", reply.reading_req_id);
    return;  // the base resends; applied next wake
  }
  if (reply.flags & H2O_REPLY_RELEARN) {
    if (reply.sensor_id != SENSOR_ID || reply.flags != H2O_REPLY_RELEARN) return;
    if (!ulp_learning()) {
      if (!ulp_start_learning()) return;  // disables the old axis pair
      water.sensor_moved(meter.signed_cycles);
      meter.cal.valid = false;
      report_cycles_last = report_cycles_previous = NAN;
    }
    calibration_status_rtc = 4;
    water.last_request = reply.reading_req_id;
    s_applied_reading = true;
    persist_calibration();
    return;
  }
  const bool reading_valid = reply.reading_whole >= 0 && reply.reading_whole <= 10000000 && reply.reading_thou <= 999;
  const double reading = (double)reply.reading_whole + (double)reply.reading_thou / 1000.0;
  const bool flowing = water_flowing(meter.signed_cycles);
  // While relearning the count resumes from where learning began, so the
  // reading is anchored there (ulp/auto_cal.h).
  const double cycle = s.mode == ULP_AC_LEARNING
                           ? retained_meter.origin + (double)s.learn_start_q16 / 65536.0
                           : meter.signed_cycles;
  if (reply.flags & H2O_REPLY_ALIGN) {
    if (reply.sensor_id != SENSOR_ID || reply.flags != H2O_REPLY_ALIGN ||
        !meter.cal.valid || ulp_learning() || !reading_valid || !report_still() ||
        flowing || std::fabs(cycle - report_cycles_last) >= FLOW_DEADBAND_CYCLES) return;
    // A peer reference sets an anchor only. Never fit a new volume factor
    // to the interval that contained the faulty magnetic calibration.
    water.count_gap();
    water.apply_reading(reading, cycle, false);
  } else if (!meter.cal.valid || !reading_valid)
    water.status = WaterCalibration::INVALID;
  else
    water.apply_reading(reading, cycle, flowing);
  water.last_request = reply.reading_req_id;
  // A reading after an automatic recalibration confirms the total.
  if (water.status != WaterCalibration::INVALID && (calibration_status_rtc == 5 || calibration_status_rtc == 6))
    calibration_status_rtc = 2;
  if (!ulp_set_direction(water.direction)) ESP_LOGE(TAG, "ULP direction update failed");
  if (!ulp_checkpoint_write()) ESP_LOGE(TAG, "Meter reading checkpoint failed");
  ulp_save_retained_meter();
  s_applied_reading = true;
  ESP_LOGI(TAG, "reading %.3f (request %u, flowing %d): status %d, total %.3f, %.7f ft3/cycle%s", reading,
           reply.reading_req_id, flowing, (int)water.status, water.water_cubic_feet, water.cubic_feet_per_cycle,
           water.factor_measured ? "" : " (default)");
}

// ---------------------------------------------------------------------------
// OTA rollback safety net. The bootloader (ours, and ESPHome's) has app
// rollback enabled: a freshly flashed image boots as PENDING_VERIFY and, if it
// resets (a deep-sleep wake counts) before marking itself valid, the bootloader
// falls back to the previous image. We mark the image valid only once the LoRa
// link is proven -- a decoded reply from the base -- so an image whose radio
// path is broken rolls itself back instead of going silent in the field.
// ---------------------------------------------------------------------------
static bool s_pending_verify = false;

static void confirm_image_if_pending(void) {
  if (!s_pending_verify) return;
  if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
    s_pending_verify = false;
    ESP_LOGW(TAG, "new firmware confirmed by a base reply; rollback cancelled");
  } else {
    ESP_LOGE(TAG, "marking the firmware valid failed");
  }
}

// ---------------------------------------------------------------------------
// One report: build + pack + transmit, then listen for the base's reply and
// apply it. Records the reply's development request id in s_last_reply_* for
// the caller. `note_latency` feeds the report-latency estimate (scheduled
// wakes only). Used by both the one-shot wake and the development loop.
// ---------------------------------------------------------------------------
static void report_once(const UlpCounterSnapshot &sample, bool have_sample, bool note_latency, bool timer_wake) {
  if (ulp_ready) {
    ulp_meter_state().temperature = MMC_TEMP_REQUEST;
    const int64_t deadline = esp_timer_get_time() + 30000;
    while (ulp_meter_state().temperature == MMC_TEMP_REQUEST && esp_timer_get_time() < deadline)
      vTaskDelay(1);
  }
  H2oReport r;
  const uint16_t mask = build_report(&r, sample, have_sample);
  uint8_t frame[160];
  const int n = h2o_pack_report(&r, mask, frame, sizeof frame);
  ESP_LOGI(TAG, "report seq=%u mode=%u total=%.3f ft3 batt=%u%% -> %d B", r.seq, r.mode,
           r.total_mcf == H2O_I64_NONE ? NAN : (double)r.total_mcf / 1000.0, r.battery_pct, n);

  s_last_reply_valid = false;
  if (n <= 0 || !sx1262_transmit(frame, (uint8_t)n, 2000)) {
    ESP_LOGW(TAG, "TX failed (%d B)", n);
    return;
  }
  if (note_latency) ulp_note_report(timer_wake);

  uint8_t rx[64];
  float rssi = 0, snr = 0;
  const int got = sx1262_receive(rx, sizeof rx, REPLY_LISTEN_MS, &rssi, &snr);
  if (got > 0 && rx[0] == H2O_MAGIC0 && rx[1] == H2O_MAGIC1 && rx[3] == H2O_MSG_REPLY) {
    H2oReply reply;
    if (h2o_unpack_reply(rx, got, &reply) && (reply.sensor_id == 0 || reply.sensor_id == SENSOR_ID)) {
      ESP_LOGI(TAG, "reply reading=%u dev=%u flags=0x%02X (rssi=%.0f snr=%.1f)", reply.reading_req_id,
               reply.dev_req_id, reply.flags, rssi, snr);
      s_last_reply_valid = true;
      s_last_reply_dev = reply.dev_req_id;
      if (have_sample) confirm_image_if_pending();
#ifndef H2O_POWER_TEST
      handle_reply(reply);
#endif
    }
  }
}

// ---------------------------------------------------------------------------
// Development mode: stop deep-sleeping, bring up Wi-Fi + the OLED + a web/OTA
// server, and report every 10 s, until the base turns the request off or the
// idle timeout fires. Mirrors the ESPHome development path (sensor.yaml).
// ---------------------------------------------------------------------------
static void draw_dev_screen(float vbat) {
  oled_clear();
  char line[32];
  std::snprintf(line, sizeof line, "v%s %s", FW_VERSION, FW_COMMIT);
  oled_text(0, 0, line);
  std::snprintf(line, sizeof line, "N %.2f Cal %d", meter.signed_cycles, calibration_status_rtc);
  oled_text(0, 2, line);
  std::snprintf(line, sizeof line, "Batt %.2f V", std::isfinite(vbat) ? vbat : 0.0);
  oled_text(0, 4, line);
  if (s_dev_wifi && s_dev_ip) {
    std::snprintf(line, sizeof line, "%u.%u.%u.%u", (unsigned)(s_dev_ip >> 24) & 0xFF,
                  (unsigned)(s_dev_ip >> 16) & 0xFF, (unsigned)(s_dev_ip >> 8) & 0xFF, (unsigned)s_dev_ip & 0xFF);
  } else if (wifi_dev_is_softap()) {
    std::snprintf(line, sizeof line, "AP WaterSensor");
  } else {
    std::snprintf(line, sizeof line, "joining WiFi...");
  }
  oled_text(0, 6, line);
  oled_display();
}

static void run_development_mode(uint16_t req_id) {
  development_served_rtc = req_id;
  s_dev_active = true;
  s_dev_last_activity = now_ms();
  ESP_LOGI(TAG, "development request %u: entering development mode", req_id);

  const bool have_oled = oled_init();
  wifi_dev_start();
  httpd_handle_t server = ota_http_start();

#ifdef H2O_POWER_TEST
  const uint32_t bench_start = now_ms();
#endif
  uint32_t last_report = 0, last_screen = 0, last_sync = 0;
  float vbat = battery_filter.reported;
  bool ended_off = false;

  while (true) {
    const uint32_t now = now_ms();
    s_dev_wifi = wifi_dev_is_connected();
    s_dev_ip = s_dev_wifi ? wifi_dev_ip() : 0;

    // Keep the meter counting and serviced (the ULP runs regardless; this
    // mirrors new samples into the rate estimate and services recalibration).
#ifdef H2O_POWER_TEST
    if (now - bench_start >= 50000) break;
#endif
    if (now - last_sync >= 1000) {
      last_sync = now;
      UlpCounterSnapshot s{};
      if (ulp_ready && ulp_sync_meter(s) && s.successes) {
        ulp_rate_update(s);
        service_calibration(s);
      }
      vbat = read_battery_volts();
      battery_filter.add(vbat);
    }

    if (now - last_report >= DEV_REPORT_MS) {
      last_report = now;
      UlpCounterSnapshot s{};
      const bool hs = ulp_ready && ulp_sync_meter(s) && s.successes;
      if (hs) note_report_cycles(meter.signed_cycles);  // flow rate between reports
      report_once(s, hs, /*note_latency=*/false, /*timer_wake=*/false);
      if (s_last_reply_valid) {
#ifndef H2O_POWER_TEST
        if (s_last_reply_dev == 0) {  // base switch turned off
          ESP_LOGI(TAG, "development request cleared by base; ending");
          ended_off = true;
          break;
        }
        if (s_last_reply_dev != development_served_rtc) {  // a newer request
          development_served_rtc = s_last_reply_dev;
          s_dev_last_activity = now;
        }
#endif
      }
    }

    if (have_oled && now - last_screen >= 500) {
      last_screen = now;
      draw_dev_screen(vbat);
    }

    if ((uint32_t)(now - s_dev_last_activity) > DEV_TIMEOUT_MS) {
      ESP_LOGW(TAG, "development mode idle %u min; ending", DEV_TIMEOUT_MS / 60000u);
      development_timed_out_rtc = development_served_rtc;
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }

  ota_http_stop(server);
  wifi_dev_stop();
  if (have_oled) oled_off();
  s_dev_active = false;
  s_dev_wifi = false;
  s_dev_ip = 0;
  s_dev_just_ended = true;  // next sleep is short so the ended-mode report goes out promptly
  (void)ended_off;
  persist_calibration();
}

// ---------------------------------------------------------------------------
// Boot
// ---------------------------------------------------------------------------
extern "C" void app_main(void) {
  // Vext on (active low) and the battery divider enabled as early as possible,
  // so the divider has settled before the ADC read.
  // gpio_config (not bare gpio_set_direction) also routes the pads to the GPIO
  // matrix: on the ESP32-S3, GPIO33-37 reset into their octal-SPI function, so
  // set_direction/set_level alone leave the divider enable undriven.
  gpio_config_t out_cfg = {};
  out_cfg.pin_bit_mask = (1ULL << PIN_VEXT) | (1ULL << PIN_BATT_EN);
  out_cfg.mode = GPIO_MODE_OUTPUT;
  gpio_config(&out_cfg);
  gpio_set_level(PIN_VEXT, 0);
  gpio_set_level(PIN_BATT_EN, 1);

  // NVS holds the meter checkpoint ("water_lp") and, in development mode, the
  // Wi-Fi driver's own data. Erase + retry if the partition is new or full
  // (e.g. first boot after the OTA-layout change).
  esp_err_t nvs_err = nvs_flash_init();
  if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
#ifdef H2O_POWER_TEST
    finish_bench();
#endif
    nvs_flash_erase();
    nvs_flash_init();
  }
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);

  {
    esp_ota_img_states_t st;
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running && esp_ota_get_state_partition(running, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
      s_pending_verify = true;
      ESP_LOGW(TAG, "new firmware in %s pending verification (needs a base reply)", running->label);
    }
  }

  const esp_sleep_wakeup_cause_t wake_cause = esp_sleep_get_wakeup_cause();
  // A ULP wake-on-flow resumes deep sleep too (the ULP kept running and must not
  // be reloaded), but it is not a scheduled wake, so it must not feed the
  // report-latency estimate.
  const bool resume = (wake_cause == ESP_SLEEP_WAKEUP_TIMER || wake_cause == ESP_SLEEP_WAKEUP_ULP) &&
                      retained_meter.signature == ULP_METER_SIGNATURE;
  const bool timer_wake = resume && wake_cause == ESP_SLEEP_WAKEUP_TIMER;

#ifdef H2O_POWER_TEST
  if (!timer_wake) {
    if (!s_pending_verify) {
      finish_bench();
    }
    bench_step = 0;
  }
  const unsigned step = bench_step++;
  const bool gated = step >= IDLE_START && step < DEV_START;
#endif
  if (resume) {
    ulp_restore_retained_meter();
    ulp_ready = true;
  } else {
    cold_boot_init();
  }
  ESP_LOGI(TAG, "boot: wake=%d resume=%d ready=%d seq=%u%s", (int)wake_cause, resume, ulp_ready, s_seq,
           wake_cause == ESP_SLEEP_WAKEUP_ULP ? " (flow)" : "");

  // --- Read the ULP count and service automatic magnetic recalibration ---
  UlpCounterSnapshot sample{};
  const bool have_sample = ulp_ready && ulp_sync_meter(sample) && sample.successes;
  if (have_sample) {
    ulp_rate_update(sample);
    service_calibration(sample);
    note_report_cycles(meter.signed_cycles);
  }

  // --- Battery (divider has been on since the very start of boot) ---
  const int64_t boot_us = esp_timer_get_time();
  if (boot_us < (int64_t)BATTERY_SETTLE_MS * 1000)
    vTaskDelay(pdMS_TO_TICKS(BATTERY_SETTLE_MS - boot_us / 1000));
  const float vbat = read_battery_volts();
  if (battery_filter.add(vbat))
    ESP_LOGI(TAG, "battery median %.3f V over %u samples", battery_filter.reported, battery_filter.count);
  else
    ESP_LOGD(TAG, "battery sample %.3f V (reporting %.3f V)", vbat, battery_filter.reported);

  // --- Build and transmit the report, then listen for the base's reply ---
  sx1262_config_t radio = sx1262_default_config();
#ifdef H2O_POWER_TEST
  if (!ulp_ready) finish_bench();
  ulp_meter_state().force_rate = gated ? 2 : 1;
  // Use a different sync word for both TX and RX to exercise real RX timeouts.
  if (step >= MISS_START && step < IDLE_START) {
    radio.sync_word_msb = 0x34;
    radio.sync_word_lsb = 0x44;
  }
#endif
  const bool radio_ok = sx1262_begin(&radio);
  if (!radio_ok) {
    ESP_LOGE(TAG, "radio init failed; will retry next wake");
  } else {
    report_once(sample, have_sample, /*note_latency=*/true, timer_wake);
    // A new image gets a few more tries to hear the base before its first deep
    // sleep (which would roll it back); one missed reply must not undo an OTA.
    for (int attempt = 0; s_pending_verify && attempt < 8; ++attempt) {
      vTaskDelay(pdMS_TO_TICKS(10000));
      report_once(sample, have_sample, /*note_latency=*/false, false);
    }
    if (s_pending_verify) ESP_LOGE(TAG, "no base reply; sleeping will roll back to the previous firmware");
    // If the base is asking for development mode (a new numbered request), stay
    // awake and serve it (Wi-Fi + web/OTA + OLED) instead of sleeping; the call
    // returns only when the session ends.
#ifdef H2O_POWER_TEST
    if (step >= DEV_START) {
      run_development_mode(1);
      finish_bench();
    }
#else
    if (s_last_reply_valid && development_wanted((float)s_last_reply_dev, development_served_rtc))
      run_development_mode(s_last_reply_dev);
#endif
  }

  // --- Choose the next cadence, arm wake-on-flow, checkpoint, sleep ---
  if (ulp_ready && ulp_sync_meter(sample)) {
    ulp_rate_update(sample);
#ifndef H2O_POWER_TEST
    // ~5 minutes of samples at 100 Hz between periodic count checkpoints.
    if ((uint32_t)(sample.attempts - retained_meter.last_checkpoint_attempts) >= 30000) {
      if (ulp_checkpoint_write()) {
        retained_meter.last_checkpoint_attempts = sample.attempts;
        ESP_LOGI(TAG, "Saved atomic count checkpoint");
      } else {
        ESP_LOGE(TAG, "Count checkpoint failed");
      }
    }
#endif
  }

  // Use the long idle period only when locked on a valid calibration and
  // actually idle; the ULP then wakes us early if a new flow starts. In every
  // other state -- flowing, uncalibrated, (re)learning, or just after applying a
  // reading (so its acknowledgement reaches the base quickly) -- stay on the
  // short period. The ULP counts through the sleep either way.
#ifdef H2O_POWER_TEST
  const bool idle_lock = gated;
#else
  const bool idle_lock =
      report_still() && meter.cal.valid && !ulp_learning() && !s_applied_reading && !s_dev_just_ended;
#endif
  const uint64_t period_us = idle_lock ? IDLE_REPORT_PERIOD_US : REPORT_PERIOD_US;
  if (ulp_ready && !ulp_set_wake_on_flow(idle_lock))
    ESP_LOGW(TAG, "wake-on-flow %s failed", idle_lock ? "arm" : "disarm");
  ulp_save_retained_meter();

  const uint32_t sleep_ms = ulp_next_sleep_ms(period_us);
  esp_sleep_enable_timer_wakeup((uint64_t)sleep_ms * 1000ULL);
#ifndef H2O_POWER_TEST
  if (idle_lock) esp_sleep_enable_ulp_wakeup();
#endif

  // Cold-sleep the radio (~0.6 uA) so its TCXO does not run through deep sleep.
  sx1262_sleep_cold();
  ESP_LOGI(TAG, "deep sleep %u ms (%s)", sleep_ms, idle_lock ? "idle, wake-on-flow armed" : "active");
  esp_deep_sleep_start();
}
