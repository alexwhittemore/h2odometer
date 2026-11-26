#include "../meter_reading.h"
#include <cassert>
#include <cmath>
int main() {
  uint32_t w, t;
  assert(parse_meter_reading("319124.815", w, t) && w == 319124 && t == 815);
  assert(parse_meter_reading("318953.23", w, t) && w == 318953 && t == 230);
  assert(parse_meter_reading("318977.06", w, t) && w == 318977 && t == 60);
  assert(parse_meter_reading("318977.006", w, t) && w == 318977 && t == 6);
  assert(parse_meter_reading("5.2", w, t) && w == 5 && t == 200);
  assert(parse_meter_reading("12", w, t) && w == 12 && t == 0);
  assert(parse_meter_reading("10000000", w, t) && w == 10000000 && t == 0);
  assert(!parse_meter_reading("10000000.001", w, t));
  assert(!parse_meter_reading("318,953.23", w, t));
  assert(!parse_meter_reading("1.2345", w, t));
  assert(!parse_meter_reading("1.", w, t));
  assert(!parse_meter_reading(".5", w, t));
  assert(!parse_meter_reading("-1", w, t));
  assert(!parse_meter_reading("", w, t));

  assert(!reading_pending(0, NAN, 1000, 2000));
  assert(reading_pending(3, NAN, 1000, 2000) && reading_pending(3, 2.0f, 1000, 2000));
  assert(!reading_pending(3, 3.0f, 1000, 2000));             // acknowledged
  assert(!reading_pending(3, NAN, 0, 2000));                 // not sent since restart
  assert(!reading_pending(3, NAN, 1000, 1000 + READING_REQUEST_TIMEOUT_MS));  // expired
  assert(reading_pending(3, NAN, 0xFFFFF000u, 0x1000u));      // millis() wrap
  assert(std::string(reading_status_text(3)) == "Total set and calibration updated");
  assert(std::string(reading_status_text(NAN)) == "No result from the sensor yet");
  assert(std::string(reading_status_text(6)).find("replaced") != std::string::npos);
  assert(std::string(magnetic_status_text(3)).find("disturbed") != std::string::npos);
  assert(std::string(magnetic_status_text(99)) == "Unknown status");
}
