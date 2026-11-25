#include "../meter_reading.h"
#include <cassert>
int main() {
  uint32_t w, h;
  assert(parse_meter_reading("318953.23", w, h) && w == 318953 && h == 23);
  assert(parse_meter_reading("318977.06", w, h) && w == 318977 && h == 6);
  assert(parse_meter_reading("5.2", w, h) && w == 5 && h == 20);
  assert(parse_meter_reading("10000000", w, h) && w == 10000000 && h == 0);
  assert(!parse_meter_reading("10000000.01", w, h));
  assert(!parse_meter_reading("318,953.23", w, h));
  assert(!parse_meter_reading("1.234", w, h));
  assert(!parse_meter_reading("1.", w, h));
  assert(!parse_meter_reading("-1", w, h));
  assert(!parse_meter_reading("", w, h));
}
