#pragma once
#include <cstdint>

// Recent magnetometer samples (microtesla) for the OLED's calibration plot.
// The main loop mirrors ~60 of the ULP's ~100 samples/s, so 128 entries hold
// about two seconds, more than the one-second plot window.
struct MagPlot {
  static constexpr unsigned N = 128;
  static constexpr uint32_t WINDOW_MS = 1000;
  uint32_t t[N];
  float v[N][3];
  unsigned head = 0, count = 0;

  void add(uint32_t ms, float x, float y, float z) {
    t[head] = ms; v[head][0] = x; v[head][1] = y; v[head][2] = z;
    head = (head + 1) % N;
    if (count < N) ++count;
  }
  // i = 0 is the newest sample.
  unsigned index(unsigned i) const { return (head + N - 1 - i) % N; }
};

static MagPlot mag_plot;
