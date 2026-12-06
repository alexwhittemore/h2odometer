#pragma once
#include <cmath>
#include <cstdint>
#if defined(ESP_PLATFORM)
#include "esp_attr.h"
#define DEVELOPMENT_RTC RTC_DATA_ATTR
#else
#define DEVELOPMENT_RTC
#endif

// Development mode requests from the base (base.yaml, requested_development_id).
// The base numbers each turn-on of its switch and sends 0 while it is off. The
// sensor serves each number once: it enters development mode for a number it
// has not served, and after its timeout it waits for a new number instead of
// needing to see the switch turned off first. NaN means nothing heard yet.

// A request the sensor should start (or restart) development mode for.
inline bool development_wanted(float request, uint32_t served) {
  return std::isfinite(request) && request >= 1.0f && uint32_t(request) != served;
}

// The base's switch is off.
inline bool development_off(float request) { return std::isfinite(request) && request < 1.0f; }

// The last request served, and the last one that ended by timing out (0:
// none). RTC memory keeps them through deep sleep but any other reset clears
// them, so after a firmware update or crash with the base's switch still on,
// the sensor serves the same request again and comes back on Wi-Fi. The timed
// out number is reported (tx_development_timeout) so the base can turn its
// switch off.
DEVELOPMENT_RTC static uint32_t development_served_rtc = 0;
DEVELOPMENT_RTC static uint32_t development_timed_out_rtc = 0;
