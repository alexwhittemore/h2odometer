#include "main/lis2mdl_tracker.h"
#include <cstdio>
#include <fstream>
#include <string>

int main(int argc, char **argv) {
  if (argc != 2) return 2;
  std::ifstream input(argv[1]);
  std::string line;
  if (!std::getline(input, line)) return 2;
  LisTracker tracker{};
  LisStartup startup{};
  unsigned previous = 0, last_ms = 0;
  while (std::getline(input, line)) {
    unsigned seq, ms;
    int16_t field[3];
    if (std::sscanf(line.c_str(), "%*[^,],%u,%u,%hd,%hd,%hd", &seq, &ms,
                    field, field + 1, field + 2) != 5) return 2;
    if (tracker.samples && (seq != previous + 1 || ms - last_ms > 40)) tracker.gap(startup);
    const auto promotions = tracker.promotions;
    tracker.push(field, startup);
    if (tracker.promotions != promotions)
      std::printf("%u ms: %c%c, %.4f turns\n", ms, 'X' + tracker.calibration.axis_a,
                  'X' + tracker.calibration.axis_b, tracker.turns());
    previous = seq;
    last_ms = ms;
  }
  std::printf("%u samples, %.5f turns, %u rejected, %u gaps, %u disturbances\n",
              tracker.samples, tracker.turns(), tracker.phase.rejected, tracker.gaps,
              tracker.learning.disturbances);
  return tracker.tracking() ? 0 : 1;
}
