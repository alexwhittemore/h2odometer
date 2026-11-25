#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Firmware identity sent from the sensor to the base as packet_transport
// floats. A float holds integers exactly only up to 2^24, so the 7-hex-digit
// (28-bit) commit is split into a 16-bit high part and a 12-bit low part,
// with bit 12 of the low part marking a build from uncommitted changes.

// "0.1.1" -> 101 (major * 10000 + minor * 100 + patch); -1 if unparsable.
static inline int32_t firmware_version_code(const char *version) {
  unsigned major = 0, minor = 0, patch = 0;
  if (std::sscanf(version, "%u.%u.%u", &major, &minor, &patch) != 3 || minor > 99 || patch > 99) return -1;
  return int32_t(major * 10000 + minor * 100 + patch);
}

// "abc1234" or "abc1234-dirty" -> high/low parts; false for "unknown".
static inline bool firmware_commit_encode(const char *commit, float &high, float &low) {
  if (std::strlen(commit) < 7) return false;
  char digits[8];
  std::memcpy(digits, commit, 7);
  digits[7] = 0;
  char *end = nullptr;
  const unsigned long value = std::strtoul(digits, &end, 16);
  if (end != digits + 7) return false;
  const bool dirty = std::strstr(commit, "-dirty") != nullptr;
  high = float(value >> 12);
  low = float((value & 0xFFF) | (dirty ? 0x1000 : 0));
  return true;
}

// Formats "0.1.1 (abc1234)" from the received values; "unknown" parts if NaN.
static inline void firmware_describe(float code, float high, float low, char *out, std::size_t size) {
  char version[16] = "unknown", commit[24] = "unknown";
  if (code == code && code >= 0) {
    const unsigned c = unsigned(code);
    std::snprintf(version, sizeof version, "%u.%u.%u", c / 10000, c / 100 % 100, c % 100);
  }
  if (high == high && low == low && high >= 0 && low >= 0) {
    const unsigned h = unsigned(high), l = unsigned(low);
    std::snprintf(commit, sizeof commit, "%04x%03x%s", h & 0xFFFF, l & 0xFFF, (l & 0x1000) ? "-dirty" : "");
  }
  std::snprintf(out, size, "%s (%s)", version, commit);
}
