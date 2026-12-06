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
// Two of the sensor's idle report periods (IDLE_REPORT_PERIOD_US, 120 s) plus
// margin, so a press just after a report still reaches the sensor.
static constexpr uint32_t READING_REQUEST_TIMEOUT_MS = 300000;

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
    case 5: return "Total set; reading didn't fit the earlier ones, so the calibration baseline restarted";
    case 6: return "Total set; two readings in a row agreed on a different volume per cycle, which replaced it";
    case -1: return "Not applied: invalid reading, or no magnetic calibration";
    default: return "Unknown status";
  }
}

// Describes the sensor's magnetic calibration status code (sensor.yaml).
inline const char *magnetic_status_text(float code) {
  if (!std::isfinite(code)) return "No result from the sensor yet";
  switch (int(code)) {
    case 0: return "Not calibrated";
    case 1: return "Capturing: run water";
    case 2: return "Calibrated";
    case 3: return "Sensor disturbed or moved: counting paused until it relearns";
    case 4: return "Waiting for water to flow to relearn the magnetic field";
    case 5: return "Relearned automatically; total unverified until the next meter reading";
    case 6: return "Disturbance over; previous calibration still fits. Total unverified until the next meter reading";
    case -1: return "Capture failed: too little or unsuitable signal";
    case -2: return "Capture timed out";
    default: return "Unknown status";
  }
}
