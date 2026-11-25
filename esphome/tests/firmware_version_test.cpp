#include <cassert>
#include <cmath>
#include <cstring>
#include "firmware_version.h"

int main() {
  assert(firmware_version_code("0.1.1") == 101);
  assert(firmware_version_code("1.12.3") == 11203);
  assert(firmware_version_code("unknown") == -1);

  float high = 0, low = 0;
  char text[48];
  assert(firmware_commit_encode("9b1b98a", high, low));
  assert(high < 16777216.0f && low < 16777216.0f);
  firmware_describe(101, high, low, text, sizeof text);
  assert(std::strcmp(text, "0.1.1 (9b1b98a)") == 0);

  assert(firmware_commit_encode("0000fff-dirty", high, low));
  firmware_describe(101, high, low, text, sizeof text);
  assert(std::strcmp(text, "0.1.1 (0000fff-dirty)") == 0);

  assert(!firmware_commit_encode("unknown", high, low));
  assert(!firmware_commit_encode("abc", high, low));
  firmware_describe(NAN, NAN, NAN, text, sizeof text);
  assert(std::strcmp(text, "unknown (unknown)") == 0);
  return 0;
}
