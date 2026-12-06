#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "sensor_mode.h"

int main() {
  assert(sensor_mode(true, true, true, true, true) == SENSOR_MODE_DEV_WIFI);
  assert(sensor_mode(true, false, false, false, true) == SENSOR_MODE_DEV_STARTING);
  assert(sensor_mode(false, false, true, true, true) == SENSOR_MODE_CAPTURE);
  assert(sensor_mode(false, false, false, true, false) == SENSOR_MODE_LEARNING);
  assert(sensor_mode(false, false, false, false, false) == SENSOR_MODE_ACTIVE);
  assert(sensor_mode(false, false, false, false, true) == SENSOR_MODE_LOW_POWER);
  assert(sensor_mode_is_development(4) && sensor_mode_is_development(5) && !sensor_mode_is_development(0));
  assert(!sensor_mode_is_development(NAN));

  float high, low;
  sensor_ip_encode("10.0.0.57", high, low);
  assert(high == 10 * 256 && low == 57);
  sensor_ip_encode("255.255.255.255", high, low);
  assert(high == 65535 && low == 65535);
  sensor_ip_encode("", high, low);
  assert(std::isnan(high) && std::isnan(low));

  char text[16];
  sensor_ip_encode("192.168.4.1", high, low);
  sensor_ip_describe(5, high, low, text, sizeof text);
  assert(!std::strcmp(text, "192.168.4.1"));
  sensor_ip_describe(4, high, low, text, sizeof text);  // left Wi-Fi: no stale address
  assert(!std::strcmp(text, "0.0.0.0"));
  sensor_ip_describe(0, high, low, text, sizeof text);
  assert(!std::strcmp(text, "0.0.0.0"));
  sensor_ip_describe(5, NAN, NAN, text, sizeof text);
  assert(!std::strcmp(text, "0.0.0.0"));
  sensor_ip_describe(NAN, high, low, text, sizeof text);
  assert(!std::strcmp(text, "0.0.0.0"));
  assert(!std::strcmp(sensor_mode_label(5), "Development mode: on Wi-Fi"));
  assert(!std::strcmp(sensor_mode_label(0), "Low-power sensing (reports every 2 minutes)"));
  assert(!std::strcmp(sensor_mode_label(NAN), "No report from the sensor yet"));
  std::puts("sensor_mode_test passed");
}
