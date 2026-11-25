#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

// Battery voltage is sampled once per wake, before the radio transmits, and
// the reported value is the median of the last WINDOW samples, refreshed once
// every WINDOW samples (~5 minutes at one wake per 10 s). The median rejects
// samples disturbed by radio or Wi-Fi current draw.
struct BatteryFilter {
  static constexpr unsigned WINDOW = 30;
  float samples[WINDOW];
  uint8_t count, head, since_report;
  float reported;  // NaN until the first sample

  void reset() { count = head = since_report = 0; reported = NAN; }

  static float median(float *v, unsigned n) {
    std::sort(v, v + n);
    return n % 2 ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
  }

  // Adds one per-wake sample; returns true when the reported value changed.
  bool add(float volts) {
    if (!std::isfinite(volts)) return false;
    samples[head] = volts;
    head = (head + 1) % WINDOW;
    if (count < WINDOW) ++count;
    ++since_report;
    // Report the first sample at once after power-up, then every WINDOW samples.
    if (std::isfinite(reported) && since_report < WINDOW) return false;
    float sorted[WINDOW];
    std::copy(samples, samples + count, sorted);
    reported = median(sorted, count);
    since_report = 0;
    return true;
  }
};

static inline float median_of_3(float a, float b, float c) {
  return std::max(std::min(a, b), std::min(std::max(a, b), c));
}
