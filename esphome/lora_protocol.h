#pragma once
#include <stdint.h>
#include <string.h>

// H2ODometer compact LoRa protocol, v1.
//
// Portable C/C++ (no platform headers); shared by the ESP-IDF sensor and the
// base's ESPHome decoder, and exercised by host tests. It replaces ESPHome's
// packet_transport, which sends every value tagged with its name (~204 B per
// report). Here a report is a fixed little-endian binary frame of ~31 B plus
// occasional extension blocks.
//
// Design rules (see "next steps.md"):
//   * One packet: it arrives complete (CRC16 ok) or is dropped.
//   * A version byte lets a base reject an unknown format cleanly.
//   * Every field has a defined "unknown" sentinel.
//   * Rarely-changing fields live in tagged extension blocks, sent only when
//     they change or every Nth report, keeping the common report small.
//   * Serialization is explicit and little-endian (no struct packing/alignment
//     or host-endianness assumptions), so the sensor and the base agree byte
//     for byte regardless of compiler or MCU.
//
// The `flags` header byte reserves bit 0 for an AEAD (AES-CCM) envelope added
// next; v1 frames are plaintext with a CRC16.

// ---------------------------------------------------------------------------
// Wire constants
// ---------------------------------------------------------------------------
#define H2O_MAGIC0 0x48u  // 'H'  -- distinguishes our frames from packet_transport
#define H2O_MAGIC1 0x32u  // '2'
#define H2O_PROTO_VERSION 1u
#define H2O_HEADER_LEN 7u  // magic0 magic1 version msg_type flags sensor_id(2)

enum {
  H2O_MSG_REPORT = 1,  // sensor -> base
  H2O_MSG_REPLY = 2,   // base -> sensor
};

// Header flags bits (bit 0 reserved for the future encrypted-body envelope).
enum { H2O_FLAG_ENCRYPTED = 1u << 0 };

// Extension block tags, and the matching ext_present / pack-selection bits.
enum {
  H2O_EXT_DIAG = 1,  // cycles, sample rate, ULP counters, calibration samples
  H2O_EXT_FW = 2,    // firmware version + commit
  H2O_EXT_CAL = 3,   // calibration ft^3 per cycle
  H2O_EXT_TEMP = 5,  // signed tenths of a degree Celsius
  H2O_EXT_DEV = 4,   // development-mode IP + timed-out request id
};
enum {
  H2O_X_DIAG = 1u << 0,
  H2O_X_FW = 1u << 1,
  H2O_X_CAL = 1u << 2,
  H2O_X_TEMP = 1u << 4,
  H2O_X_DEV = 1u << 3,
};

// "Unknown" sentinels.
#define H2O_U8_NONE 0xFFu
#define H2O_U16_NONE 0xFFFFu
#define H2O_I32_NONE ((int32_t)(-2147483647 - 1))
#define H2O_I64_NONE ((int64_t)0x8000000000000000LL)
// float unknown is NaN (h2o_f32_is_none()).

// ---------------------------------------------------------------------------
// Decoded structures (native types; the wire form is produced by pack/unpack)
// ---------------------------------------------------------------------------
typedef struct {
  uint16_t sensor_id;
  // Core (always present)
  uint16_t seq;             // heartbeat / sequence (hb); wraps
  uint8_t mode;             // SensorMode code (md); H2O_U8_NONE = unknown
  uint8_t cal_status;       // magnetic calibration status code (cs)
  uint8_t reading_status;   // mechanical reading status code (vs)
  uint8_t battery_pct;      // battery estimate % (bp), 0..100; H2O_U8_NONE unknown
  uint16_t battery_mv;      // battery voltage in mV (bv); H2O_U16_NONE unknown
  int64_t total_mcf;        // water total, ft^3 * 1000 (wt); H2O_I64_NONE unknown
  int32_t flow_mgpm;        // flow, gal/min * 1000 (fr); H2O_I32_NONE unknown
  uint16_t reading_ack;     // applied mechanical-reading request id (ra); 0 = none

  // Which extension blocks this frame carried (H2O_X_* bits). The packer takes
  // the selection separately; the unpacker fills this in.
  uint32_t ext_present;

  // EXT_DIAG
  float cycles;             // signed disc cycles (cy)
  uint16_t sample_hz_x10;   // magnetometer sample rate, Hz * 10 (us)
  uint16_t cal_samples;     // calibration capture sample count (sa)
  uint32_t ulp_health;      // ULP sampler health / successes (uh)
  uint32_t ulp_rejected;    // ULP rejected samples (ur)
  uint32_t ulp_errors;      // ULP read errors (ue)

  // EXT_FW
  uint32_t fw_version;      // firmware_version_code() (fv)
  uint32_t fw_commit;       // commit28 | (dirty << 28)  (reconstructs fh/fl)

  // EXT_CAL
  float cf_per_cycle;       // calibration ft^3 per cycle (vf)

  int16_t temperature_x10, die_x10;  // valid only with H2O_X_TEMP

  // EXT_DEV
  uint32_t ip;              // IPv4 as ih<<16 | il; 0 = none
  uint16_t dev_timeout_id;  // development request id that timed out (dt); 0 = none
} H2oReport;

typedef struct {
  uint16_t sensor_id;       // target sensor id (0 = broadcast, current behaviour)
  uint16_t reading_req_id;  // mechanical-reading request id (ri); 0 = none
  int32_t reading_whole;    // requested reading, whole ft^3 (rw)
  uint16_t reading_thou;    // requested reading, thousandths 0..999 (rt)
  uint16_t dev_req_id;      // development request id (di); 0 = none
  uint8_t flags;            // bit 0 = calibration capture requested
} H2oReply;

// V3 0.5.3+ uses the existing numbered reading/ack fields for these
// one-shot commands. The legacy capture switch remains independent.
enum { H2O_REPLY_CALIBRATE = 1u << 0, H2O_REPLY_RELEARN = 2, H2O_REPLY_ALIGN = 4 };

// ---------------------------------------------------------------------------
// Little-endian put/get helpers (advance the cursor)
// ---------------------------------------------------------------------------
static inline int h2o_f32_is_none(float f) { return f != f; }  // NaN
static inline float h2o_f32_none(void) {
  union { uint32_t u; float f; } v;
  v.u = 0x7FC00000u;  // quiet NaN
  return v.f;
}

static inline void h2o__pu8(uint8_t **p, uint8_t v) { *(*p)++ = v; }
static inline void h2o__pu16(uint8_t **p, uint16_t v) { h2o__pu8(p, (uint8_t)v); h2o__pu8(p, (uint8_t)(v >> 8)); }
static inline void h2o__pu32(uint8_t **p, uint32_t v) { h2o__pu16(p, (uint16_t)v); h2o__pu16(p, (uint16_t)(v >> 16)); }
static inline void h2o__pu64(uint8_t **p, uint64_t v) { h2o__pu32(p, (uint32_t)v); h2o__pu32(p, (uint32_t)(v >> 32)); }
static inline void h2o__pf32(uint8_t **p, float f) { union { uint32_t u; float f; } v; v.f = f; h2o__pu32(p, v.u); }

static inline uint8_t h2o__gu8(const uint8_t **p) { return *(*p)++; }
static inline uint16_t h2o__gu16(const uint8_t **p) { uint16_t a = h2o__gu8(p); return (uint16_t)(a | ((uint16_t)h2o__gu8(p) << 8)); }
static inline uint32_t h2o__gu32(const uint8_t **p) { uint32_t a = h2o__gu16(p); return a | ((uint32_t)h2o__gu16(p) << 16); }
static inline uint64_t h2o__gu64(const uint8_t **p) { uint64_t a = h2o__gu32(p); return a | ((uint64_t)h2o__gu32(p) << 32); }
static inline float h2o__gf32(const uint8_t **p) { union { uint32_t u; float f; } v; v.u = h2o__gu32(p); return v.f; }

// CRC16-CCITT (poly 0x1021, init 0xFFFF), over the frame excluding the CRC.
static inline uint16_t h2o_crc16(const uint8_t *data, int len) {
  uint16_t crc = 0xFFFFu;
  for (int i = 0; i < len; ++i) {
    crc ^= (uint16_t)data[i] << 8;
    for (int b = 0; b < 8; ++b) crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
  }
  return crc;
}

// ---------------------------------------------------------------------------
// Report pack / unpack
// ---------------------------------------------------------------------------
// Returns the frame length, or 0 if it would not fit in `cap`. `ext_mask`
// selects which extension blocks to include (H2O_X_* bits).
static inline int h2o_pack_report(const H2oReport *r, uint32_t ext_mask, uint8_t *out, int cap) {
  if (cap < (int)H2O_HEADER_LEN + 22 + 2) return 0;
  uint8_t *p = out;
  h2o__pu8(&p, H2O_MAGIC0); h2o__pu8(&p, H2O_MAGIC1);
  h2o__pu8(&p, H2O_PROTO_VERSION); h2o__pu8(&p, H2O_MSG_REPORT);
  h2o__pu8(&p, 0 /*flags*/); h2o__pu16(&p, r->sensor_id);
  // core
  h2o__pu16(&p, r->seq);
  h2o__pu8(&p, r->mode); h2o__pu8(&p, r->cal_status); h2o__pu8(&p, r->reading_status);
  h2o__pu8(&p, r->battery_pct); h2o__pu16(&p, r->battery_mv);
  h2o__pu64(&p, (uint64_t)r->total_mcf);
  h2o__pu32(&p, (uint32_t)r->flow_mgpm);
  h2o__pu16(&p, r->reading_ack);
  // Extensions: tag(1) len(1) payload. Each len must match the unpacker.
  if (ext_mask & H2O_X_DIAG) {
    if ((int)(p - out) + 2 + 20 + 2 > cap) return 0;
    h2o__pu8(&p, H2O_EXT_DIAG); h2o__pu8(&p, 20);
    h2o__pf32(&p, r->cycles); h2o__pu16(&p, r->sample_hz_x10); h2o__pu16(&p, r->cal_samples);
    h2o__pu32(&p, r->ulp_health); h2o__pu32(&p, r->ulp_rejected); h2o__pu32(&p, r->ulp_errors);
  }
  if (ext_mask & H2O_X_FW) {
    if ((int)(p - out) + 2 + 8 + 2 > cap) return 0;
    h2o__pu8(&p, H2O_EXT_FW); h2o__pu8(&p, 8);
    h2o__pu32(&p, r->fw_version); h2o__pu32(&p, r->fw_commit);
  }
  if (ext_mask & H2O_X_CAL) {
    if ((int)(p - out) + 2 + 4 + 2 > cap) return 0;
    h2o__pu8(&p, H2O_EXT_CAL); h2o__pu8(&p, 4);
    h2o__pf32(&p, r->cf_per_cycle);
  }
  if (ext_mask & H2O_X_DEV) {
    if ((int)(p - out) + 2 + 6 + 2 > cap) return 0;
    h2o__pu8(&p, H2O_EXT_DEV); h2o__pu8(&p, 6);
    h2o__pu32(&p, r->ip); h2o__pu16(&p, r->dev_timeout_id);
  }
  if (ext_mask & H2O_X_TEMP) {
    if ((int)(p - out) + 6 + 2 > cap) return 0;
    h2o__pu8(&p, H2O_EXT_TEMP); h2o__pu8(&p, 4);
    h2o__pu16(&p, (uint16_t)r->temperature_x10);
    h2o__pu16(&p, (uint16_t)r->die_x10);
  }
  // CRC over the whole frame so far.
  if ((int)(p - out) + 2 > cap) return 0;
  uint16_t crc = h2o_crc16(out, (int)(p - out));
  h2o__pu16(&p, crc);
  return (int)(p - out);
}

// Validates magic, version, type and CRC, then fills `out`. Returns 1 on
// success, 0 on any malformation. Unknown extension tags are skipped by length.
static inline int h2o_unpack_report(const uint8_t *buf, int len, H2oReport *out) {
  if (len < (int)H2O_HEADER_LEN + 22 + 2) return 0;
  if (buf[0] != H2O_MAGIC0 || buf[1] != H2O_MAGIC1) return 0;
  if (buf[2] != H2O_PROTO_VERSION || buf[3] != H2O_MSG_REPORT) return 0;
  if (h2o_crc16(buf, len - 2) != (uint16_t)(buf[len - 2] | ((uint16_t)buf[len - 1] << 8))) return 0;
  memset(out, 0, sizeof(*out));
  out->cycles = h2o_f32_none();
  out->cf_per_cycle = h2o_f32_none();
  const uint8_t *p = buf + 4;  // skip magic/version/type
  (void)h2o__gu8(&p);          // flags (encryption handled by a caller layer)
  out->sensor_id = h2o__gu16(&p);
  out->seq = h2o__gu16(&p);
  out->mode = h2o__gu8(&p); out->cal_status = h2o__gu8(&p); out->reading_status = h2o__gu8(&p);
  out->battery_pct = h2o__gu8(&p); out->battery_mv = h2o__gu16(&p);
  out->total_mcf = (int64_t)h2o__gu64(&p);
  out->flow_mgpm = (int32_t)h2o__gu32(&p);
  out->reading_ack = h2o__gu16(&p);
  const uint8_t *end = buf + (len - 2);  // extensions run up to the CRC
  while (p + 2 <= end) {
    uint8_t tag = h2o__gu8(&p);
    uint8_t elen = h2o__gu8(&p);
    if (p + elen > end) return 0;
    const uint8_t *q = p;
    if (tag == H2O_EXT_DIAG && elen >= 20) {
      out->cycles = h2o__gf32(&q); out->sample_hz_x10 = h2o__gu16(&q); out->cal_samples = h2o__gu16(&q);
      out->ulp_health = h2o__gu32(&q); out->ulp_rejected = h2o__gu32(&q); out->ulp_errors = h2o__gu32(&q);
      out->ext_present |= H2O_X_DIAG;
    } else if (tag == H2O_EXT_FW && elen >= 8) {
      out->fw_version = h2o__gu32(&q); out->fw_commit = h2o__gu32(&q);
      out->ext_present |= H2O_X_FW;
    } else if (tag == H2O_EXT_CAL && elen >= 4) {
      out->cf_per_cycle = h2o__gf32(&q);
      out->ext_present |= H2O_X_CAL;
    } else if (tag == H2O_EXT_DEV && elen >= 6) {
      out->ip = h2o__gu32(&q); out->dev_timeout_id = h2o__gu16(&q);
      out->ext_present |= H2O_X_DEV;
    } else if (tag == H2O_EXT_TEMP && elen == 4) {
      out->temperature_x10 = (int16_t)h2o__gu16(&q);
      out->die_x10 = (int16_t)h2o__gu16(&q);
      out->ext_present |= H2O_X_TEMP;
    }
    p += elen;  // skip unknown/oversized by declared length
  }
  return 1;
}

// ---------------------------------------------------------------------------
// Reply pack / unpack
// ---------------------------------------------------------------------------
#define H2O_REPLY_LEN ((int)H2O_HEADER_LEN + 11 + 2)
static inline int h2o_pack_reply(const H2oReply *r, uint8_t *out, int cap) {
  if (cap < H2O_REPLY_LEN) return 0;
  uint8_t *p = out;
  h2o__pu8(&p, H2O_MAGIC0); h2o__pu8(&p, H2O_MAGIC1);
  h2o__pu8(&p, H2O_PROTO_VERSION); h2o__pu8(&p, H2O_MSG_REPLY);
  h2o__pu8(&p, 0 /*flags*/); h2o__pu16(&p, r->sensor_id);
  h2o__pu16(&p, r->reading_req_id);
  h2o__pu32(&p, (uint32_t)r->reading_whole);
  h2o__pu16(&p, r->reading_thou);
  h2o__pu16(&p, r->dev_req_id);
  h2o__pu8(&p, r->flags);
  uint16_t crc = h2o_crc16(out, (int)(p - out));
  h2o__pu16(&p, crc);
  return (int)(p - out);
}

static inline int h2o_unpack_reply(const uint8_t *buf, int len, H2oReply *out) {
  if (len < H2O_REPLY_LEN) return 0;
  if (buf[0] != H2O_MAGIC0 || buf[1] != H2O_MAGIC1) return 0;
  if (buf[2] != H2O_PROTO_VERSION || buf[3] != H2O_MSG_REPLY) return 0;
  if (h2o_crc16(buf, len - 2) != (uint16_t)(buf[len - 2] | ((uint16_t)buf[len - 1] << 8))) return 0;
  memset(out, 0, sizeof(*out));
  const uint8_t *p = buf + 4;
  (void)h2o__gu8(&p);
  out->sensor_id = h2o__gu16(&p);
  out->reading_req_id = h2o__gu16(&p);
  out->reading_whole = (int32_t)h2o__gu32(&p);
  out->reading_thou = h2o__gu16(&p);
  out->dev_req_id = h2o__gu16(&p);
  out->flags = h2o__gu8(&p);
  return 1;
}

// Reconstruct the legacy firmware_version.h fh/fl halves from fw_commit, so the
// base can keep publishing the same two values (and feed firmware_describe()).
static inline void h2o_fw_commit_halves(uint32_t fw_commit, float *high, float *low) {
  const uint32_t commit28 = fw_commit & 0x0FFFFFFFu;
  const uint32_t dirty = (fw_commit >> 28) & 1u;
  *high = (float)((commit28 >> 12) & 0xFFFFu);
  *low = (float)((commit28 & 0xFFFu) | (dirty ? 0x1000u : 0u));
}
