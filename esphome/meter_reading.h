#pragma once
#include <cstdint>
#include <string>

// Parse decimal cubic feet without ever passing the full value through a float.
// Return whole feet and hundredths as integers that float transport can represent exactly.
inline bool parse_meter_reading(const std::string &text, uint32_t &whole, uint32_t &hundredths) {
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
      if (++places > 2) return false;
      frac = frac * 10 + n;
    }
  }
  if (!digits || (decimal && !places) || integer > 10000000 || (integer == 10000000 && frac != 0)) return false;
  if (places == 1) frac *= 10;
  whole = integer;
  hundredths = frac;
  return true;
}
