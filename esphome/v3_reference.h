#pragma once
#include "v4_link.h"

// Base-only state. Never send these commands to older firmware, which
// interprets any nonzero request number as an ordinary mechanical reading.
struct V3Reference {
  uint16_t token = 0;
  uint8_t action = 0;
  uint32_t started = 0, reference_at = 0;
  int64_t reference = H2O_I64_NONE;
  const char *status = "Idle";

  bool pending(uint32_t now) {
    if (action && now - started >= 300000u) {
      action = 0;
      status = "Expired without confirmation";
    }
    return action != 0;
  }

  void queue(uint8_t command, uint32_t now, uint32_t &serial, float ack) {
    if (pending(now)) return;
    do { serial = uint16_t(serial + 1); } while (!serial || serial == ack);
    token = serial;
    started = now;
    action = command;
    reference = H2O_I64_NONE;
    status = command == H2O_REPLY_RELEARN ? "Waiting for V3" : "Waiting for quiet V4 and V3";
  }

  void observe(const v4::Report &r, uint32_t now) {
    if (!pending(now) || action != H2O_REPLY_ALIGN) return;
    reference_at = now;
    reference = r.supports_meter && r.axes && r.mode == v4::idle && !(r.flags & 1) &&
        r.total_mcf >= 0 && r.total_mcf <= 10000000000LL ? r.total_mcf : H2O_I64_NONE;
  }

  void reply(const H2oReport &r, H2oReply &out, uint32_t now) {
    if (r.sensor_id != 1 || !pending(now)) return;
    if (r.reading_ack == token) {
      status = action == H2O_REPLY_RELEARN ? "Relearn acknowledged" : "Alignment acknowledged";
      action = 0;
      return;
    }
    if (!(r.ext_present & H2O_X_FW) || (r.fw_version != 503 && r.fw_version != 504) || out.reading_req_id) return;
    if (action == H2O_REPLY_ALIGN) {
      if (reference == H2O_I64_NONE || now - reference_at > 130000u ||
          r.mode != 0 || r.flow_mgpm != 0 || (r.cal_status != 2 && r.cal_status != 5 && r.cal_status != 6)) return;
      out.reading_whole = reference / 1000;
      out.reading_thou = reference % 1000;
    } else {
      out.reading_whole = -1;  // invalid as a mechanical reading
    }
    out.flags = action;
    out.reading_req_id = token;
    status = "Sent, waiting for V3 acknowledgment";
  }
};
