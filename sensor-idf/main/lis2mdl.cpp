#include "soc/rtc_cntl_reg.h"
#include <algorithm>
#include <atomic>
#include "dev_hooks.h"
#include "die_temperature.h"
#include "lis_meter.h"
#include "lis_bus.h"
#include "ulp_lis_main.h"
#include "ulp_riscv.h"
#include "ulp_common.h"
#include "nvs.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "../../esphome/battery_filter.h"
#include "esp_ota_ops.h"
#include "nvs_flash.h"
#include "ota_http.h"
#include "wifi_dev.h"
#include <cstdio>
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_check.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ssd1306.h"
#include "sx1262.h"
#include "../../esphome/v4_link.h"
#include "esp_random.h"

namespace {
constexpr char TAG[] = "LIS2MDL";
constexpr gpio_num_t interrupt_pin = GPIO_NUM_3;
constexpr gpio_num_t vext = GPIO_NUM_36;
constexpr float ut_per_count = 0.15f;
RTC_DATA_ATTR static LisMeter lis_meter;
RTC_DATA_ATTR static uint32_t checkpoint_samples;
RTC_DATA_ATTR static unsigned wakes;

RTC_DATA_ATTR static bool dirty;
RTC_DATA_ATTR static bool storage_error;
RTC_DATA_ATTR static bool armed;
RTC_DATA_ATTR static bool retry_counter;
RTC_DATA_ATTR static uint32_t sleep_samples;
static std::atomic<bool> save_for_ota, saved_for_ota;
static volatile LisShared &lp = *reinterpret_cast<volatile LisShared *>(ulp_lis);
static_assert(sizeof(LisShared) == sizeof(ulp_lis));
extern const uint8_t bin_start[] asm("_binary_ulp_lis_main_bin_start");
extern const uint8_t bin_end[] asm("_binary_ulp_lis_main_bin_end");
static httpd_handle_t server;
static bool radio_ready;
#ifdef H2O_POWER_TEST
RTC_DATA_ATTR static unsigned bench_step;
#endif
static std::atomic<unsigned> radio_attempts, tx_done, replies;
static bool stop_requested;
static bool wifi_failed;
RTC_DATA_ATTR static uint16_t sequence;

static std::atomic<uint32_t> last_activity_ms;
constexpr uint32_t session_ms = 30 * 60 * 1000;

uint32_t now_ms() { return esp_timer_get_time() / 1000; }

void show_network() {
  const uint32_t ip = wifi_dev_ip();
  char label[24];
  snprintf(label, sizeof(label), "%s %u.%u.%u.%u", wifi_dev_is_softap() ? "AP" : "OTA",
           unsigned(ip >> 24), unsigned(ip >> 16 & 255), unsigned(ip >> 8 & 255), unsigned(ip & 255));
  oled_text(0, 0, ip ? label : "OTA reconnecting");
}

void check_session() {
  const uint32_t last = last_activity_ms.load();
  if (server && now_ms() - last >= (stop_requested ? 25000u : session_ms)) {
    ota_http_stop(server);
    server = nullptr;
    wifi_dev_stop();
    stop_requested = false;
  }
}

struct Field {
  int16_t axis[3];
};

struct Reading {
  uint32_t ms;
  Field field;
};

constexpr uint32_t capacity = 4096;
static Reading readings[capacity];
static uint32_t written;
static portMUX_TYPE capture_lock = portMUX_INITIALIZER_UNLOCKED;
static LisTracker snapshot;

esp_err_t tracking_get(httpd_req_t *req) {
  if (!ota_http_authorized(req)) {
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"H2ODometer\"");
    httpd_resp_set_status(req, "401 Unauthorized");
    return httpd_resp_sendstr(req, "Authentication required");
  }
  portENTER_CRITICAL(&capture_lock);
  const LisTracker current = snapshot;
  const uint32_t sequence = written;
  portEXIT_CRITICAL(&capture_lock);
  char body[576];
  snprintf(body, sizeof(body),
           "{\"mode\":\"%s\",\"axes\":\"%c%c\",\"turns\":%.6f,\"samples\":%u,"
           "\"next_seq\":%u,\"gaps\":%u,\"rejected\":%u,\"clipped\":%u,"
           "\"calibrations\":%u,\"disturbances\":%u,\"wakes\":%u,\"boot_ms\":%u,\"tx_attempts\":%u,\"tx_done\":%u,\"replies\":%u}",
           current.tracking() ? "tracking" : "learning",
           current.calibration.valid ? 'X' + current.calibration.axis_a : '-',
           current.calibration.valid ? 'X' + current.calibration.axis_b : '-',
           current.turns(), unsigned(current.samples), unsigned(sequence), unsigned(current.gaps),
           unsigned(current.phase.rejected), unsigned(current.clipped), unsigned(current.promotions),
           unsigned(current.learning.disturbances), wakes, unsigned(now_ms()),
           radio_attempts.load(), tx_done.load(), replies.load());
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_sendstr(req, body);
}

esp_err_t capture_get(httpd_req_t *req) {
  if (!ota_http_authorized(req)) {
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"H2ODometer\"");
    httpd_resp_set_status(req, "401 Unauthorized");
    return httpd_resp_sendstr(req, "Authentication required");
  }
  char query[64], cursor[16];
  uint32_t start = 0;
  if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
      httpd_query_key_value(query, "from", cursor, sizeof(cursor)) == ESP_OK)
    start = strtoul(cursor, nullptr, 10);
  portENTER_CRITICAL(&capture_lock);
  const uint32_t end = written;
  portEXIT_CRITICAL(&capture_lock);
  if (start > end) start = 0;
  if (end - start > capacity) start = end - capacity;
  httpd_resp_set_type(req, "text/csv");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  char buffer[1024] = "seq,boot_ms,x_raw,y_raw,z_raw\n";
  size_t used = strlen(buffer);
  for (uint32_t seq = start; seq < end; ++seq) {
    portENTER_CRITICAL(&capture_lock);
    const bool expired = written - seq > capacity;
    const Reading reading = readings[seq % capacity];
    portEXIT_CRITICAL(&capture_lock);
    if (expired) continue;
    const auto &axes = reading.field.axis;
    used += snprintf(buffer + used, sizeof(buffer) - used, "%u,%u,%d,%d,%d\n",
                     unsigned(seq), unsigned(reading.ms), axes[0], axes[1], axes[2]);
    if (used > sizeof(buffer) - 64) {
      if (httpd_resp_send_chunk(req, buffer, used) != ESP_OK) return ESP_FAIL;
      used = 0;
    }
  }
  if (used && httpd_resp_send_chunk(req, buffer, used) != ESP_OK) return ESP_FAIL;
  return httpd_resp_send_chunk(req, nullptr, 0);
}


// The ULP is the only sampler. A short rendezvous protects multiword
// snapshots and the occasional CPU temperature read on the same RTC pins.
static bool acquire() {
  lp.paused = 1;
  __sync_synchronize();
  for (int i=0; i<500; ++i) {
    if (!lp.busy) return true;
    esp_rom_delay_us(10);
  }
  lp.paused = 0;
  return false;
}

static void release() {
  __sync_synchronize();
  lp.paused = 0;
}

static void checkpoint() {
  if (!dirty) return;
  nvs_handle_t h;
  storage_error = true;
  if (nvs_flash_init() != ESP_OK || nvs_open("lis_meter", NVS_READWRITE, &h) != ESP_OK) return;
  if (nvs_set_blob(h, "v1", &lis_meter, sizeof lis_meter) == ESP_OK && nvs_commit(h) == ESP_OK) {
    dirty = storage_error = false;
    checkpoint_samples = lis_meter.tracker.samples;
  }
  nvs_close(h);
}

static void restore() {
  nvs_handle_t h;
  size_t size = sizeof lis_meter;
  if (nvs_flash_init() != ESP_OK) storage_error = true;
  else if (nvs_open("lis_meter", NVS_READONLY, &h) == ESP_OK) {
    static LisMeter saved;
    if (nvs_get_blob(h, "v1", &saved, &size) == ESP_OK && size == sizeof lis_meter) {
      lis_meter = saved;
      lis_meter.water.count_gap();
      lis_meter.tracker.phase.phase_valid = 0;
      if (!lis_meter.tracker.tracking())
        ulp_ac_begin_learning(&lis_meter.tracker.learning, lis_meter.tracker.phase.turns_q16);
    } else storage_error = true;
    nvs_close(h);
  }
  if (!lis_meter.tracker.samples) ulp_ac_begin_learning(&lis_meter.tracker.learning, 0);
  checkpoint_samples = lis_meter.tracker.samples;
}

static void configure_pins() {
  for (gpio_num_t pin : {GPIO_NUM_4, GPIO_NUM_6}) {
    ESP_ERROR_CHECK(rtc_gpio_init(pin));
    ESP_ERROR_CHECK(rtc_gpio_set_level(pin, 1));
    ESP_ERROR_CHECK(rtc_gpio_set_direction(pin, RTC_GPIO_MODE_INPUT_OUTPUT_OD));
    ESP_ERROR_CHECK(rtc_gpio_pullup_en(pin));
  }
  ESP_ERROR_CHECK(rtc_gpio_init(interrupt_pin));
  ESP_ERROR_CHECK(rtc_gpio_set_direction(interrupt_pin, RTC_GPIO_MODE_INPUT_ONLY));
  ESP_ERROR_CHECK(rtc_gpio_pulldown_en(interrupt_pin));
}

// GPIO3 is DRDY during acquisition and the latched field interrupt in standby.
// Shut off both sources before handing the pin to EXT1 or another image.
static void stop_counter() {
  REG_CLR_BIT(RTC_CNTL_ULP_CP_TIMER_REG, RTC_CNTL_ULP_CP_GPIO_WAKEUP_ENA);
  ulp_riscv_timer_stop();
  ESP_ERROR_CHECK(rtc_gpio_wakeup_disable(interrupt_pin));
  REG_SET_BIT(RTC_CNTL_ULP_CP_TIMER_REG, RTC_CNTL_ULP_CP_GPIO_WAKEUP_CLR);
}

static void resume_counter(bool gpio = true) {
  // The ULP temporarily needs this timer while the sensor filter settles.
  ESP_ERROR_CHECK(ulp_set_wakeup_period(0, 3500));
  if (gpio) ESP_ERROR_CHECK(rtc_gpio_wakeup_enable(interrupt_pin, GPIO_INTR_HIGH_LEVEL));
  ulp_riscv_cfg_t cfg = ULP_RISCV_DEFAULT_CONFIG();
  if (gpio) cfg.wakeup_source = ULP_RISCV_WAKEUP_SOURCE_GPIO;
  ESP_ERROR_CHECK(ulp_riscv_config_and_run(&cfg));
}

static bool start_counter() {
  ESP_ERROR_CHECK(ulp_riscv_load_binary(bin_start, bin_end-bin_start));
  configure_pins();
  uint8_t who = 0;
  if (!lis_transfer(0x4f, &who, 1, 1) || who != 0x40 || !lis_write(0x60, 0x20)) return false;
  vTaskDelay(pdMS_TO_TICKS(60));
  if (!lis_xyz_mode()) return false;
  lis_meter.restore(const_cast<LisShared &>(lp));
#ifdef H2O_POWER_TEST
  lp.continuous = 1;
#endif
  const uint32_t before = lp.samples;
  // A preceding image may have disabled the RTC CPU across an OTA reset.
  REG_CLR_BIT(RTC_CNTL_COCPU_DISABLE_REG, RTC_CNTL_DISABLE_RTC_CPU);
#ifdef H2O_POWER_TEST
  resume_counter(false);
#else
  resume_counter();
#endif
  vTaskDelay(pdMS_TO_TICKS(300));
  return lp.samples-before >= 20 && lp.samples-before <= 40;
}

static int16_t temperature = INT16_MIN;
static void sync_meter() {
  temperature = INT16_MIN;
  if (!acquire()) return;
  dirty |= lis_meter.sync(const_cast<LisShared &>(lp));
  uint8_t t[2];
  if (lis_transfer(0x6e, t, 2, 1)) temperature = int16_t(t[0] | (t[1]<<8));
  wakes = lp.wakes;
  release();
  portENTER_CRITICAL(&capture_lock);
  snapshot = lis_meter.tracker;
  portEXIT_CRITICAL(&capture_lock);
  dirty |= lis_meter.tracker.samples - checkpoint_samples >= 30000;
}

void start_session() {
  stop_requested = false;
  if (server && !wifi_dev_is_connected() && now_ms() - last_activity_ms.load() >= 25000u) {
    ota_http_stop(server);
    server = nullptr;
    wifi_dev_stop();
  }
  if (server) {
    dev_ota_activity();
    return;
  }
  if (nvs_flash_init() == ESP_OK && wifi_dev_start()) {
    server = ota_http_start();
    if (server) {
      const httpd_uri_t capture = {.uri = "/field.csv", .method = HTTP_GET, .handler = capture_get,
                                   .user_ctx = nullptr};
      ESP_ERROR_CHECK(httpd_register_uri_handler(server, &capture));
      const httpd_uri_t counter = {.uri = "/tracker", .method = HTTP_GET, .handler = tracking_get,
                                   .user_ctx = nullptr};
      ESP_ERROR_CHECK(httpd_register_uri_handler(server, &counter));
    }
    if (!server) wifi_dev_stop();
  }
  if (!server) ESP_LOGE(TAG, "Wi-Fi OTA unavailable");
  dev_ota_activity();
  wifi_failed = !server;
}

constexpr gpio_num_t fem_power = GPIO_NUM_7, fem_enable = GPIO_NUM_2;

void output_pin(gpio_num_t pin, int level) {
  ESP_ERROR_CHECK(gpio_reset_pin(pin));
  // gpio_reset_pin enables a pull-up, including on held low power controls.
  ESP_ERROR_CHECK(gpio_set_pull_mode(pin, GPIO_FLOATING));
  ESP_ERROR_CHECK(gpio_set_direction(pin, GPIO_MODE_OUTPUT));
  ESP_ERROR_CHECK(gpio_set_level(pin, level));
}

bool begin_radio() {
  output_pin(fem_power, 1);
  output_pin(GPIO_NUM_5, 0);
  output_pin(GPIO_NUM_46, 0);
  output_pin(fem_enable, 1);
  ESP_ERROR_CHECK(gpio_reset_pin(GPIO_NUM_14));
  ESP_ERROR_CHECK(gpio_set_direction(GPIO_NUM_14, GPIO_MODE_INPUT));
  auto config = sx1262_default_config();
  config.tx_power_dbm = 5;
  return sx1262_begin(&config);
}

static float read_battery_volts() {
  adc_oneshot_unit_handle_t unit = nullptr;
  adc_oneshot_unit_init_cfg_t unit_cfg = {};
  unit_cfg.unit_id = ADC_UNIT_1;
  if (adc_oneshot_new_unit(&unit_cfg, &unit) != ESP_OK) return NAN;
  adc_oneshot_chan_cfg_t chan_cfg = {};
  chan_cfg.atten = ADC_ATTEN_DB_12;
  chan_cfg.bitwidth = ADC_BITWIDTH_DEFAULT;
  adc_oneshot_config_channel(unit, ADC_CHANNEL_0, &chan_cfg);

  adc_cali_handle_t cali = nullptr;
  adc_cali_curve_fitting_config_t cali_cfg = {};
  cali_cfg.unit_id = ADC_UNIT_1;
  cali_cfg.chan = ADC_CHANNEL_0;
  cali_cfg.atten = ADC_ATTEN_DB_12;
  cali_cfg.bitwidth = ADC_BITWIDTH_DEFAULT;
  const bool have_cali = adc_cali_create_scheme_curve_fitting(&cali_cfg, &cali) == ESP_OK;

  auto read_once = [&]() -> float {
    int raw = 0;
    if (adc_oneshot_read(unit, ADC_CHANNEL_0, &raw) != ESP_OK) return NAN;
    int mv = 0;
    if (have_cali && adc_cali_raw_to_voltage(cali, raw, &mv) == ESP_OK) return mv / 1000.0f;
    // Fallback without calibration: 12 bit over the 12 dB (~3.1 V) full scale.
    return raw / 4095.0f * 3.1f;
  };
  const float a = read_once(), b = read_once(), c = read_once();

  if (have_cali) adc_cali_delete_scheme_curve_fitting(cali);
  adc_oneshot_del_unit(unit);
  return median_of_3(a, b, c) * 4.9f;
}

static uint16_t battery_mv;

v4::Request exchange(bool idle) {
  v4::Report report{};
  report.seq = ++sequence;
  report.ack = storage_error ? 0 : lis_meter.acknowledged;
  report.mode = idle ? v4::idle : v4::active;
  if (wifi_failed || retry_counter) report.mode = v4::failed;
  if (server) {
    report.ip = wifi_dev_ip();
    report.mode = wifi_dev_is_softap() ? v4::hotspot : wifi_dev_is_connected() ? v4::connected : v4::joining;
  }
  report.wakes = wakes;
  report.die_x10 = die_temperature_x10();
  report.temperature_raw = temperature;
  const auto &current = lis_meter.tracker;
  const auto &water = lis_meter.water;
  report.total_mcf = water.valid ? llround(water.water_cubic_feet * 1000) : H2O_I64_NONE;
  report.factor = water.cubic_feet_per_cycle;
  report.calibrations = current.promotions;
  report.errors = lp.errors;
  report.reading_status = water.status;
  report.flags = (storage_error ? 1 : 0) | (water.factor_measured ? 2 : 0);
  report.battery_mv = battery_mv;
  report.turns = current.turns();
  report.samples = current.samples;
  report.rejected = current.phase.rejected;
  report.gaps = current.gaps + current.clipped;
  if (current.tracking())
    report.axes = current.calibration.axis_a == 1 ? 2 : current.calibration.axis_b == 1 ? 1 : 3;
  uint8_t packet[v4::report_size];
  v4::pack(report, packet);
  ++radio_attempts;
  // V4.3 KCT8103L CTX is GPIO5, V4.2 GC1109 CPS is GPIO46.
  // DIO2 provides the complementary switch control on both boards.
  gpio_set_level(GPIO_NUM_5, 1);
  gpio_set_level(GPIO_NUM_46, 1);
  const bool sent = sx1262_transmit(packet, sizeof(packet), 500);
  gpio_set_level(GPIO_NUM_5, 0);
  gpio_set_level(GPIO_NUM_46, 0);
  if (!sent) return {};
  ++tx_done;
  uint8_t response[64];
  const int size = sx1262_receive(response, sizeof(response), 450, nullptr, nullptr);
  v4::Request request{};
  if (!v4::decode(response, size, report.seq, request)) return {};
  ++replies;
  if (request.token == lis_meter.acknowledged) return {};
  return request;
}


static void sleep_node(bool idle) {
  if (radio_ready) sx1262_sleep_cold();
  gpio_set_level(fem_enable, 0);
  gpio_set_level(fem_power, 0);
  gpio_hold_en(fem_power);
  gpio_set_level(vext, 1);
  gpio_hold_en(vext);
  gpio_set_level(GPIO_NUM_37, 0);
  gpio_hold_en(GPIO_NUM_37);
  gpio_deep_sleep_hold_en();
  armed = false;
  if (lp.idle && acquire()) {
    if (lp.idle) {
      armed = true;
      stop_counter();
      REG_CLR_BIT(RTC_CNTL_COCPU_CTRL_REG, RTC_CNTL_COCPU_CLK_FO);
      ESP_ERROR_CHECK(esp_sleep_enable_ext1_wakeup_io(1ULL << interrupt_pin, ESP_EXT1_WAKEUP_ANY_HIGH));
    }
    release();
  }
  if (!armed) {
    ESP_ERROR_CHECK(esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON));
    ESP_ERROR_CHECK(esp_sleep_enable_ulp_wakeup());
  }
  uint64_t delay = idle && armed ? 115000000ULL + esp_random()%5000000 : 9400000ULL + esp_random()%400000;
  ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup(delay));
  sleep_samples = lp.samples;
  esp_deep_sleep_start();
}

void plot(const Field *history, int head, int length, bool online) {
  oled_clear();
  char label[32];
  snprintf(label, sizeof(label), "LIS2 p-p uT wake:%u", wakes);
  if (online) show_network();
  else oled_text(0, 0, label);
  for (int axis = 0; axis < 3; ++axis) {
    int low = 32767, high = -32768;
    for (int point = 0; point < length; ++point) {
      const int value = history[point].axis[axis];
      low = std::min(low, value);
      high = std::max(high, value);
    }
    snprintf(label, sizeof(label), "%c%.1f", 'X' + axis, (high - low) * ut_per_count);
    oled_text(0, 2 + axis * 2, label);
    int previous = -1;
    for (int point = 90 - length; point < 90; ++point) {
      const int value = history[(head + point) % 90].axis[axis];
      const int row = 16 + axis * 16 - 7 * (2 * value - high - low) / std::max(64, high - low);
      if (previous < 0) previous = row;
      for (int pixel = std::min(previous, row); pixel <= std::max(previous, row); ++pixel)
        oled_pixel(38 + point, pixel);
      previous = row;
    }
  }
  oled_display();
}


static void development_session() {
  gpio_set_level(vext, 0);
  vTaskDelay(pdMS_TO_TICKS(100));
  const bool display = oled_init();
  if (acquire()) {
    lp.continuous = 1;
    if ((lp.idle || lp.settling) && lis_xyz_mode()) {
      if (lp.settling) ulp_riscv_timer_stop();
      lp.idle = 0;
      lp.settling = 0;
      lp.discard = 2;
      lp.quiet = 0;
    }
    release();
  }
  start_session();
  Field history[90] = {};
  int head=0, length=0;
  uint32_t last = now_ms(), last_plot = 0, sample_index = lp.samples;
  uint32_t previous_ms = 0;
  while (server) {
    if (save_for_ota.load()) {
      sync_meter();
      dirty = true;
      checkpoint();
      stop_counter();
      saved_for_ota.store(true);
      // HTTP task will reset after the update.
      vTaskSuspend(nullptr);
    }
    check_session();
    if (!server) break;
    const uint32_t end = lp.samples;
    if (end != sample_index) {
      Field field{};
      const uint32_t timestamp = now_ms();
      if (end - sample_index > 63) sample_index = end - 63;
      while (sample_index != end) {
        for (int i=0;i<3;++i) field.axis[i] = lp.history[sample_index % 64][i];
        ++sample_index;
        // Backdate buffered samples using the nominal LIS output period.
        portENTER_CRITICAL(&capture_lock);
        // A batch can follow an OLED update at less than the nominal period.
        // Keep the CSV clock monotone across batch boundaries.
        previous_ms = std::max(previous_ms + 1, timestamp - 10*(end-sample_index));
        readings[written++ % capacity] = {previous_ms, field};
        portEXIT_CRITICAL(&capture_lock);
      }
      if (display && now_ms()-last_plot >= 50) {
        last_plot = now_ms();
        history[head] = field;
        head = (head+1)%90;
        length = std::min(90,length+1);
        plot(history,head,length,true);
      }
    }
    if (now_ms()-last >= 10000) {
      last = now_ms();
      sync_meter();
      const auto req = radio_ready ? exchange(false) : v4::Request{};
      if (req.command == v4::stop) stop_requested = true;
      if (req.command == v4::start) start_session();
      if (req.command == v4::start || req.command == v4::stop) lis_meter.acknowledged = req.token;
      if (lis_meter.apply(req, true)) dirty = true;
      checkpoint();
    }
    vTaskDelay(1);
  }
  if (display) oled_off();
  gpio_set_level(vext, 1);
  lp.continuous = 0;
}
}

void dev_ota_activity() { last_activity_ms.store(now_ms()); }
void dev_ota_before_reboot() {
  dev_ota_activity();
  save_for_ota.store(true);
  for (int i=0; i<200 && !saved_for_ota.load(); ++i) vTaskDelay(1);
}


static void run_node(void *) {
  const auto cause = esp_sleep_get_wakeup_cause();
  const bool cold = cause != ESP_SLEEP_WAKEUP_TIMER && cause != ESP_SLEEP_WAKEUP_ULP && cause != ESP_SLEEP_WAKEUP_EXT1;
  esp_ota_img_states_t state;
  const bool pending = esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
                       state == ESP_OTA_IMG_PENDING_VERIFY;
  gpio_deep_sleep_hold_dis();
  gpio_hold_dis(fem_power);
  gpio_hold_dis(vext);
  gpio_hold_dis(GPIO_NUM_37);
  output_pin(GPIO_NUM_37, 1);
  output_pin(vext, 1);
  bool healthy = true;
  // A lost DRDY must not leave a motionless counter reporting indefinitely.
  // The independent CPU report timer bounds recovery to the next check-in.
#ifndef H2O_POWER_TEST
  if (cause == ESP_SLEEP_WAKEUP_TIMER && !armed && !lp.idle &&
      lp.samples == sleep_samples) retry_counter = true;
#endif
  if (cold || retry_counter) {
    if (cold) restore();
    else {
      stop_counter();
      vTaskDelay(pdMS_TO_TICKS(10));
      lis_meter.tracker.phase.phase_valid = 0;
      lis_meter.water.count_gap();
    }
    armed = false;
    healthy = start_counter();
    retry_counter = !healthy;
    if (!healthy) wifi_failed = true;
  }
  bool parked = !cold && armed;
  if (parked) {
    configure_pins();
    if (cause == ESP_SLEEP_WAKEUP_EXT1 || rtc_gpio_get_level(interrupt_pin)) {
      resume_counter();
      parked = false;
    }
    // A later crossing stays latched and fires as soon as EXT1 is armed.
  }
  radio_ready = begin_radio();
  const float volts = read_battery_volts();
  battery_mv = std::isfinite(volts) ? uint16_t(lroundf(volts*1000)) : 0;
  gpio_set_level(GPIO_NUM_37, 0);
  if (healthy) sync_meter();
  auto req = radio_ready ? exchange(lp.idle) : v4::Request{};
  if (pending) {
    for (int retry=0; radio_ready && !replies.load() && retry<4; ++retry) {
      vTaskDelay(pdMS_TO_TICKS(1000));
      req = exchange(false);
    }
    if (!replies.load() || !healthy) {
      stop_counter();
      vTaskDelay(pdMS_TO_TICKS(10));
      for (auto pin : {GPIO_NUM_4, GPIO_NUM_6, interrupt_pin}) rtc_gpio_deinit(pin);
      esp_restart();
    }
#ifdef H2O_POWER_TEST
    if (!esp_ota_check_rollback_is_possible()) esp_restart();
#endif
    ESP_ERROR_CHECK(esp_ota_mark_app_valid_cancel_rollback());
  }
  if (req.command == v4::start || req.command == v4::stop) lis_meter.acknowledged = req.token;
  if (healthy && req.command == v4::reading) {
    sync_meter();
    if (lis_meter.apply(req, !lp.idle)) dirty = true;
  }
  if (req.command == v4::start) {
    if (parked) resume_counter();
    development_session();
  }
  if (!healthy) {
    stop_counter();
    ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup(30000000ULL));
    if (radio_ready) sx1262_sleep_cold();
    gpio_set_level(fem_power, 0);
    gpio_hold_en(fem_power);
    gpio_deep_sleep_hold_en();
    esp_deep_sleep_start();
  }
  checkpoint();
#ifdef H2O_POWER_TEST
  if (cold) {
    if (!pending) ESP_ERROR_CHECK(esp_ota_mark_app_invalid_rollback_and_reboot());
    bench_step = 0;
  }
  if (!cold && !lp.samples) ESP_ERROR_CHECK(esp_ota_mark_app_invalid_rollback_and_reboot());
  // Same image and workload for three timer intervals then three DRDY intervals.
  if (++bench_step == 4) {
    stop_counter();
    vTaskDelay(pdMS_TO_TICKS(10));
    resume_counter();
  }
  if (bench_step >= 7) {
    stop_counter();
    vTaskDelay(pdMS_TO_TICKS(10));
    for (auto pin : {GPIO_NUM_4, GPIO_NUM_6, interrupt_pin}) rtc_gpio_deinit(pin);
    ESP_ERROR_CHECK(esp_ota_mark_app_invalid_rollback_and_reboot());
  }
  sleep_node(false);
#else
  sleep_node(lp.idle && !req.command);
#endif
}

extern "C" void app_main() {
  if (xTaskCreate(run_node, "water_v4", 12288, nullptr, 4, nullptr) != pdPASS) esp_restart();
}
