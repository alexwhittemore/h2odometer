#include <cassert>
#include <cmath>
#include <cstring>
#include "lora_protocol.h"

// Build/run: c++ -std=c++17 -I. tests/lora_protocol_test.cpp && ./a.out

static H2oReport sample_report() {
  H2oReport r;
  memset(&r, 0, sizeof r);
  r.sensor_id = 0xABCD;
  r.seq = 1234;
  r.mode = 1;                 // ACTIVE
  r.cal_status = 2;
  r.reading_status = 1;
  r.battery_pct = 87;
  r.battery_mv = 3912;
  r.total_mcf = (int64_t)123456789;   // 123456.789 ft^3
  r.flow_mgpm = -1500;                // negative is representable (sentinel aside)
  r.reading_ack = 42;
  r.cycles = 98765.432f;
  r.sample_hz_x10 = 1001;             // 100.1 Hz
  r.cal_samples = 600;
  r.ulp_health = 3000000u;
  r.ulp_rejected = 12u;
  r.ulp_errors = 3u;
  r.fw_version = 409;                 // 0.4.9
  r.fw_commit = (0x8d2c5c3u & 0x0FFFFFFFu) | (1u << 28);  // dirty
  r.cf_per_cycle = 0.004456f;
  r.ip = (192u << 24) | (168u << 16) | (1u << 8) | 50u;
  r.dev_timeout_id = 7;
  return r;
}

static void expect_eq_report_core(const H2oReport &a, const H2oReport &b) {
  assert(a.sensor_id == b.sensor_id && a.seq == b.seq && a.mode == b.mode);
  assert(a.cal_status == b.cal_status && a.reading_status == b.reading_status);
  assert(a.battery_pct == b.battery_pct && a.battery_mv == b.battery_mv);
  assert(a.total_mcf == b.total_mcf && a.flow_mgpm == b.flow_mgpm && a.reading_ack == b.reading_ack);
}

int main() {
  uint8_t buf[128];

  // Core-only report round-trips, and is the advertised compact size.
  H2oReport r = sample_report();
  int n = h2o_pack_report(&r, 0, buf, sizeof buf);
  assert(n == (int)H2O_HEADER_LEN + 22 + 2);  // 31 bytes
  H2oReport d;
  assert(h2o_unpack_report(buf, n, &d) == 1);
  expect_eq_report_core(r, d);
  assert(d.ext_present == 0);

  // Each source can independently be unavailable. Negative values are signed.
  r.temperature_x10 = -124;
  r.die_x10 = INT16_MIN;
  n = h2o_pack_report(&r, H2O_X_TEMP, buf, sizeof buf);
  assert(n == 37 && h2o_unpack_report(buf, n, &d));
  assert(d.ext_present == H2O_X_TEMP && d.temperature_x10 == -124 && d.die_x10 == INT16_MIN);
  assert(!h2o_pack_report(&r, H2O_X_TEMP, buf, n-1));
  r.die_x10 = 413;

  // All extensions round-trip.
  n = h2o_pack_report(&r, H2O_X_DIAG | H2O_X_FW | H2O_X_CAL | H2O_X_DEV | H2O_X_TEMP, buf, sizeof buf);
  assert(n > 31);
  assert(h2o_unpack_report(buf, n, &d) == 1);
  expect_eq_report_core(r, d);
  assert(d.ext_present == (H2O_X_DIAG | H2O_X_FW | H2O_X_CAL | H2O_X_DEV | H2O_X_TEMP));
  assert(d.temperature_x10 == -124 && d.die_x10 == 413);
  assert(std::fabs(d.cycles - r.cycles) < 1e-3f);
  assert(d.sample_hz_x10 == r.sample_hz_x10 && d.cal_samples == r.cal_samples);
  assert(d.ulp_health == r.ulp_health && d.ulp_rejected == r.ulp_rejected && d.ulp_errors == r.ulp_errors);
  assert(d.fw_version == r.fw_version && d.fw_commit == r.fw_commit);
  assert(std::fabs(d.cf_per_cycle - r.cf_per_cycle) < 1e-7f);
  assert(d.ip == r.ip && d.dev_timeout_id == r.dev_timeout_id);

  // Common report (core + the two every-report-ish diag/fw blocks) stays small.
  int common = h2o_pack_report(&r, H2O_X_DIAG | H2O_X_FW, buf, sizeof buf);
  assert(common <= 63);

  // Sentinels survive a round trip.
  H2oReport u;
  memset(&u, 0, sizeof u);
  u.sensor_id = 1;
  u.mode = H2O_U8_NONE; u.battery_pct = H2O_U8_NONE; u.battery_mv = H2O_U16_NONE;
  u.total_mcf = H2O_I64_NONE; u.flow_mgpm = H2O_I32_NONE;
  n = h2o_pack_report(&u, 0, buf, sizeof buf);
  assert(h2o_unpack_report(buf, n, &d) == 1);
  assert(d.mode == H2O_U8_NONE && d.battery_pct == H2O_U8_NONE && d.battery_mv == H2O_U16_NONE);
  assert(d.total_mcf == H2O_I64_NONE && d.flow_mgpm == H2O_I32_NONE);

  // CRC rejection: flip one payload byte.
  n = h2o_pack_report(&r, 0, buf, sizeof buf);
  buf[10] ^= 0x01;
  assert(h2o_unpack_report(buf, n, &d) == 0);
  buf[10] ^= 0x01;
  assert(h2o_unpack_report(buf, n, &d) == 1);  // restored

  // Bad magic / version / type / truncation are rejected.
  uint8_t b2[128]; memcpy(b2, buf, n);
  b2[0] = 'X'; assert(h2o_unpack_report(b2, n, &d) == 0);
  memcpy(b2, buf, n); b2[2] = 2; assert(h2o_unpack_report(b2, n, &d) == 0);  // version 2
  memcpy(b2, buf, n); b2[3] = H2O_MSG_REPLY; assert(h2o_unpack_report(b2, n, &d) == 0);  // wrong type
  assert(h2o_unpack_report(buf, n - 1, &d) == 0);  // truncated
  assert(h2o_unpack_report(buf, 4, &d) == 0);

  // An unknown extension tag is skipped by its declared length (forward compat).
  n = h2o_pack_report(&r, H2O_X_FW, buf, sizeof buf);
  // Rewrite the FW tag (byte at header+core) to an unknown tag id 0x7E, keep len/crc
  // by repacking through a hand edit is fragile; instead verify a known-good frame
  // with a trailing unknown block is accepted. Append tag=0x7E len=3 before CRC:
  {
    uint8_t f[128];
    int base = h2o_pack_report(&r, 0, f, sizeof f);     // 31
    // Rebuild: header+core (29 bytes, i.e. base-2 CRC) + unknown ext + new CRC.
    int body = base - 2;
    f[body++] = 0x7E; f[body++] = 3; f[body++] = 1; f[body++] = 2; f[body++] = 3;
    uint16_t crc = h2o_crc16(f, body);
    f[body++] = (uint8_t)crc; f[body++] = (uint8_t)(crc >> 8);
    assert(h2o_unpack_report(f, body, &d) == 1);
    assert(d.ext_present == 0);  // unknown tag ignored, no crash
  }

  // Reply round-trips and is the fixed small size.
  H2oReply rep; memset(&rep, 0, sizeof rep);
  rep.sensor_id = 0; rep.reading_req_id = 9; rep.reading_whole = 123456; rep.reading_thou = 789;
  rep.dev_req_id = 3; rep.flags = H2O_REPLY_CALIBRATE;
  int rn = h2o_pack_reply(&rep, buf, sizeof buf);
  assert(rn == H2O_REPLY_LEN);
  H2oReply rd;
  assert(h2o_unpack_reply(buf, rn, &rd) == 1);
  assert(rd.reading_req_id == 9 && rd.reading_whole == 123456 && rd.reading_thou == 789);
  assert(rd.dev_req_id == 3 && (rd.flags & H2O_REPLY_CALIBRATE));
  buf[8] ^= 0x01;  // corrupt
  assert(h2o_unpack_reply(buf, rn, &rd) == 0);
  // A report must not parse as a reply and vice versa.
  n = h2o_pack_report(&r, 0, buf, sizeof buf);
  assert(h2o_unpack_reply(buf, n, &rd) == 0);

  // Firmware commit halves reconstruct the legacy fh/fl encoding.
  float hi, lo;
  h2o_fw_commit_halves(r.fw_commit, &hi, &lo);
  assert((unsigned)hi == ((0x8d2c5c3u >> 12) & 0xFFFFu));
  assert(((unsigned)lo & 0xFFF) == (0x8d2c5c3u & 0xFFFu));
  assert(((unsigned)lo & 0x1000));  // dirty bit

  return 0;
}
