#pragma once
#include "lora_protocol.h"

namespace v4 {
constexpr uint16_t id = 0x7584;
constexpr uint8_t report_type = 3, reply_type = 4;
constexpr int legacy_report_size = 38, temperature_size = 42, report_size = 66;
constexpr int reply_size = 13, reading_size = 21;
constexpr uint64_t max_mcf = 999999999999ULL;
enum Command : uint8_t { none, start, stop, reading };
enum Mode : uint8_t { idle, active, joining, connected, hotspot, failed };

struct Report {
  uint16_t seq, ack;
  Mode mode;
  uint32_t ip;
  float turns;
  uint32_t samples, rejected, gaps;
  uint8_t axes;
  uint32_t wakes;
  int16_t temperature_raw = INT16_MIN;  // LIS2MDL, 8 LSB/°C relative to 25 °C
  int16_t die_x10 = INT16_MIN;
  int64_t total_mcf = H2O_I64_NONE;
  float factor = 0;
  uint32_t errors = 0, calibrations = 0;
  uint16_t battery_mv = 0;
  int8_t reading_status = 0;
  uint8_t flags = 0;  // bit 0 = checkpoint error, bit 1 = measured factor
  bool supports_meter = false;
  float temperature_c() const {
    return temperature_raw == INT16_MIN ? h2o_f32_none() : 25.0f + temperature_raw / 8.0f;
  }
};

inline uint8_t *header(uint8_t *data, uint8_t type, uint16_t seq) {
  uint8_t *cursor = data;
  h2o__pu8(&cursor, H2O_MAGIC0);
  h2o__pu8(&cursor, H2O_MAGIC1);
  h2o__pu8(&cursor, H2O_PROTO_VERSION);
  h2o__pu8(&cursor, type);
  h2o__pu16(&cursor, id);
  h2o__pu16(&cursor, seq);
  return cursor;
}

inline bool valid(const uint8_t *data, int len, int expected, uint8_t type) {
  if (len != expected || data[0] != H2O_MAGIC0 || data[1] != H2O_MAGIC1 ||
      data[2] != H2O_PROTO_VERSION || data[3] != type) return false;
  const uint8_t *target = data + 4, *crc = data + len - 2;
  return h2o__gu16(&target) == id && h2o__gu16(&crc) == h2o_crc16(data, len - 2);
}

inline void pack(const Report &report, uint8_t (&data)[report_size]) {
  auto cursor = header(data, report_type, report.seq);
  h2o__pu16(&cursor, report.ack);
  h2o__pu8(&cursor, report.mode);
  h2o__pu32(&cursor, report.ip);
  h2o__pf32(&cursor, report.turns);
  h2o__pu32(&cursor, report.samples);
  h2o__pu32(&cursor, report.rejected);
  h2o__pu32(&cursor, report.gaps);
  h2o__pu8(&cursor, report.axes);
  h2o__pu32(&cursor, report.wakes);
  h2o__pu16(&cursor, uint16_t(report.temperature_raw));
  h2o__pu16(&cursor, uint16_t(report.die_x10));
  h2o__pu64(&cursor, uint64_t(report.total_mcf));
  h2o__pf32(&cursor, report.factor);
  h2o__pu32(&cursor, report.errors);
  h2o__pu32(&cursor, report.calibrations);
  h2o__pu16(&cursor, report.battery_mv);
  h2o__pu8(&cursor, uint8_t(report.reading_status));
  h2o__pu8(&cursor, report.flags);
  h2o__pu16(&cursor, h2o_crc16(data, report_size - 2));
}

inline bool unpack(const uint8_t *data, int len, Report &report) {
  if (!valid(data, len, report_size, report_type) && !valid(data, len, temperature_size, report_type)
      && !valid(data, len, legacy_report_size, report_type)) return false;
  const uint8_t *cursor = data + 6;
  report = {};
  report.seq = h2o__gu16(&cursor);
  report.ack = h2o__gu16(&cursor);
  report.mode = Mode(h2o__gu8(&cursor));
  report.ip = h2o__gu32(&cursor);
  report.turns = h2o__gf32(&cursor);
  report.samples = h2o__gu32(&cursor);
  report.rejected = h2o__gu32(&cursor);
  report.gaps = h2o__gu32(&cursor);
  report.axes = h2o__gu8(&cursor);
  report.wakes = h2o__gu32(&cursor);
  report.temperature_raw = len >= temperature_size ? int16_t(h2o__gu16(&cursor)) : INT16_MIN;
  report.die_x10 = len >= temperature_size ? int16_t(h2o__gu16(&cursor)) : INT16_MIN;
  if (len == report_size) {
    report.supports_meter = true;
    report.total_mcf = int64_t(h2o__gu64(&cursor));
    report.factor = h2o__gf32(&cursor);
    report.errors = h2o__gu32(&cursor);
    report.calibrations = h2o__gu32(&cursor);
    report.battery_mv = h2o__gu16(&cursor);
    report.reading_status = int8_t(h2o__gu8(&cursor));
    report.flags = h2o__gu8(&cursor);
  }
  return report.mode <= failed && report.axes <= 3;
}

struct Request {
  uint16_t token;
  Command command;
  uint64_t mcf = 0;
};

inline void reply(uint16_t seq, Request request, uint8_t (&data)[reply_size]) {
  auto cursor = header(data, reply_type, seq);
  h2o__pu16(&cursor, request.token);
  h2o__pu8(&cursor, request.command);
  h2o__pu16(&cursor, h2o_crc16(data, reply_size - 2));
}

inline void reading_reply(uint16_t seq, Request request, uint8_t (&data)[reading_size]) {
  auto cursor = header(data, reply_type, seq);
  h2o__pu16(&cursor, request.token);
  h2o__pu8(&cursor, reading);
  h2o__pu64(&cursor, request.mcf);
  h2o__pu16(&cursor, h2o_crc16(data, reading_size - 2));
}

inline bool decode(const uint8_t *data, int len, uint16_t seq, Request &request) {
  if (!valid(data, len, reply_size, reply_type) && !valid(data, len, reading_size, reply_type)) return false;
  const uint8_t *cursor = data + 6;
  if (h2o__gu16(&cursor) != seq) return false;
  request.token = h2o__gu16(&cursor);
  request.command = Command(h2o__gu8(&cursor));
  if (len == reading_size) {
    request.mcf = h2o__gu64(&cursor);
    return request.command == reading && request.token && request.mcf <= max_mcf;
  }
  return request.command <= stop && (request.command == none || request.token != 0);
}
}
