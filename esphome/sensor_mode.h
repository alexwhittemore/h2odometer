#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>

// What the sensor is doing, sent with every report (tx_mode) so the base can
// show it without Wi-Fi. Shared by the sensor and the base.
enum SensorMode : int {
  SENSOR_MODE_LOW_POWER = 0,     // idle and calibrated: reports every 2 minutes
  SENSOR_MODE_ACTIVE = 1,        // water flowing: reports every 10 seconds
  SENSOR_MODE_LEARNING = 2,      // learning the magnetic field (uncalibrated or relearning)
  SENSOR_MODE_CAPTURE = 3,       // manual magnetic calibration capture
  SENSOR_MODE_DEV_STARTING = 4,  // development mode, joining Wi-Fi
  SENSOR_MODE_DEV_WIFI = 5,      // development mode, on Wi-Fi
};

inline int sensor_mode(bool development, bool wifi_connected, bool capturing, bool learning, bool idle) {
  if (development) return wifi_connected ? SENSOR_MODE_DEV_WIFI : SENSOR_MODE_DEV_STARTING;
  if (capturing) return SENSOR_MODE_CAPTURE;
  if (learning) return SENSOR_MODE_LEARNING;
  return idle ? SENSOR_MODE_LOW_POWER : SENSOR_MODE_ACTIVE;
}

inline bool sensor_mode_is_development(float code) {
  return std::isfinite(code) && (int(code) == SENSOR_MODE_DEV_STARTING || int(code) == SENSOR_MODE_DEV_WIFI);
}

// The sensor's IPv4 address in two 16-bit halves: a float holds only 24 bits
// exactly. NaN when it has none.
inline void sensor_ip_encode(const char *ip, float &high, float &low) {
  unsigned a, b, c, d;
  if (ip && std::sscanf(ip, "%u.%u.%u.%u", &a, &b, &c, &d) == 4 && a < 256 && b < 256 && c < 256 && d < 256) {
    high = float(a * 256 + b);
    low = float(c * 256 + d);
  } else {
    high = low = NAN;
  }
}

// Fixed label for each mode, shown by the base's Sensor Mode entity.
inline const char *sensor_mode_label(float code) {
  if (!std::isfinite(code)) return "No report from the sensor yet";
  switch (int(code)) {
    case SENSOR_MODE_LOW_POWER: return "Low-power sensing (reports every 2 minutes)";
    case SENSOR_MODE_ACTIVE: return "Water flowing (reports every 10 seconds)";
    case SENSOR_MODE_LEARNING: return "Learning the magnetic field (reports every 10 seconds)";
    case SENSOR_MODE_CAPTURE: return "Magnetic calibration capture";
    case SENSOR_MODE_DEV_STARTING: return "Development mode: joining Wi-Fi";
    case SENSOR_MODE_DEV_WIFI: return "Development mode: on Wi-Fi";
    default: return "Unknown mode";
  }
}

// The sensor's Wi-Fi address while it is on Wi-Fi in development mode, and
// 0.0.0.0 in every other mode (so a stale address is never shown).
inline void sensor_ip_describe(float code, float ip_high, float ip_low, char *out, size_t size) {
  if (std::isfinite(code) && int(code) == SENSOR_MODE_DEV_WIFI && std::isfinite(ip_high) && std::isfinite(ip_low) &&
      ip_high >= 0 && ip_high <= 65535 && ip_low >= 0 && ip_low <= 65535)
    std::snprintf(out, size, "%u.%u.%u.%u", unsigned(ip_high) >> 8, unsigned(ip_high) & 255, unsigned(ip_low) >> 8,
                  unsigned(ip_low) & 255);
  else
    std::snprintf(out, size, "0.0.0.0");
}
