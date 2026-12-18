#include <cassert>
#include "../v3_reference.h"
#include "../water_calibration.h"

int main() {
  V3Reference ref;
  H2oReport r{};
  r.sensor_id = 1;
  r.ext_present = H2O_X_FW;
  r.fw_version = 501;
  r.cal_status = 2;
  uint32_t serial = 65535;
  auto send = [&](uint32_t t) {
    H2oReply out{};
    out.sensor_id = 1;
    ref.reply(r, out, t);
    return out;
  };
  ref.queue(H2O_REPLY_RELEARN, 1, serial, 1);
  assert(serial == 2 && !send(2).reading_req_id);
  r.fw_version = 504;
  assert(send(3).flags == H2O_REPLY_RELEARN && send(4).reading_req_id == 2);
  r.reading_ack = 2;
  assert(!send(5).reading_req_id && !ref.pending(6));
  ref.queue(H2O_REPLY_ALIGN, 7, serial, 2);
  assert(!send(8).reading_req_id);
  v4::Report v{};
  v.supports_meter = true;
  v.axes = 3;
  v.total_mcf = 319430038;
  v.mode = v4::active;
  ref.observe(v, 9);
  assert(!send(10).reading_req_id);
  v.mode = v4::idle;
  ref.observe(v, 11);
  r.mode = 1;
  assert(!send(12).reading_req_id);
  r.mode = 0;
  r.cal_status = 4;
  assert(!send(13).reading_req_id);
  r.cal_status = 5;
  auto out = send(14);
  assert(out.flags == H2O_REPLY_ALIGN && out.reading_whole == 319430 && out.reading_thou == 38);
  uint8_t buf[H2O_REPLY_LEN];
  H2oReply decoded{};
  assert(h2o_pack_reply(&out, buf, sizeof buf) == sizeof buf);
  assert(h2o_unpack_reply(buf, sizeof buf, &decoded) && decoded.flags == H2O_REPLY_ALIGN);
  assert(!send(140000).reading_req_id && !ref.pending(300007));
  WaterCalibration w;
  w.migrate(0.0029829, 319428.5, 24000, -1, true);
  w.sensor_moved(-24000);
  assert(w.water_cubic_feet == 319428.5 && w.observe(-24025));
  w.count_gap();
  assert(w.apply_reading(319430.038, -24025, false) == WaterCalibration::BASELINE);
  assert(w.cubic_feet_per_cycle == 0.0029829 && w.water_cubic_feet == 319430.038);
}
