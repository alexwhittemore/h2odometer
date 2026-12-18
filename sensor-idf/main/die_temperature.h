#pragma once
#include <cmath>
#include "driver/temperature_sensor.h"

// ESP32-S3 die temperature. Keep the driver installed during development,
// but enable the peripheral only for the report's measurement.
inline int16_t die_temperature_x10() {
  static temperature_sensor_handle_t handle = nullptr;
  if (!handle) {
    const temperature_sensor_config_t cfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    if (temperature_sensor_install(&cfg, &handle) != ESP_OK) return INT16_MIN;
  }
  if (temperature_sensor_enable(handle) != ESP_OK) return INT16_MIN;
  float value = 0;
  const auto result = temperature_sensor_get_celsius(handle, &value);
  temperature_sensor_disable(handle);
  return result == ESP_OK && std::isfinite(value) ? int16_t(lroundf(value * 10)) : INT16_MIN;
}
