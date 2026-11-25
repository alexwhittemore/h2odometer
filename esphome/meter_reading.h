#pragma once
#include <cmath>
#include <cstdint>
#include <string>

// Parse decimal cubic feet without ever passing the full value through a float.
// Returns whole feet and thousandths as integers that float transport can
// represent exactly. Accepts 0 to 10000000 with up to three decimal places.
inline bool parse_meter_reading(const std::string &text, uint32_t &whole, uint32_t &thousandths) {
  if (text.empty()) return false;
  uint32_t integer = 0, frac = 0;
  unsigned digits = 0, places = 0;
  bool decimal = false;
  for (char c : text) {
    if (c == '.' && !decimal && digits != 0) { decimal = true; continue; }
    if (c < '0' || c > '9') return false;
    const uint32_t n = static_cast<uint32_t>(c - '0');
    if (!decimal) {
      if (integer > 1000000 || (integer == 1000000 && n > 0)) return false;
      integer = integer * 10 + n;
      ++digits;
    } else {
      if (++places > 3) return false;
      frac = frac * 10 + n;
    }
  }
  if (!digits || (decimal && !places) || integer > 10000000 || (integer == 10000000 && frac != 0)) return false;
  for (; places < 3; ++places) frac *= 10;
  whole = integer;
  thousandths = frac;
  return true;
}

// A reading is only true when it is taken, so the base stops sending one the
// sensor has not applied within this time rather than let it apply later.
static constexpr uint32_t READING_REQUEST_TIMEOUT_MS = 120000;

inline bool reading_acknowledged(uint32_t request, float ack) {
  return request != 0 && std::isfinite(ack) && ack >= 0 && uint32_t(ack) == request;
}
// True while the base should keep sending its latest request: sent (sent_ms,
// nonzero) during this boot, unacknowledged, and not yet timed out.
inline bool reading_pending(uint32_t request, float ack, uint32_t sent_ms, uint32_t now_ms) {
  return request != 0 && sent_ms != 0 && uint32_t(now_ms - sent_ms) < READING_REQUEST_TIMEOUT_MS &&
         !reading_acknowledged(request, ack);
}

// Describes the sensor's WaterCalibration::Status code for the base's page.
inline const char *reading_status_text(float code) {
  if (!std::isfinite(code)) return "No result from the sensor yet";
  switch (int(code)) {
    case 0: return "No reading applied yet";
    case 1: return "Total set; calibration baseline started";
    case 2: return "Total set; calibration updates once 1 ft3 has passed since the baseline";
    case 3: return "Total set and calibration updated";
    case 4: return "Total set; water was flowing, so calibration was not changed";
    case -1: return "Rejected: invalid reading, or no magnetic calibration";
    case -2: return "Rejected: lower than the calibration baseline reading";
    case -3: return "Rejected: over 10% from the calibration. Check the reading, or apply it as a new baseline";
    default: return "Unknown status";
  }
}
