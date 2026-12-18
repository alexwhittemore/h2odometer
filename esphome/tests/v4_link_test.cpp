#include <initializer_list>
#include "../v4_link.h"
#include <cassert>

int main() {
  v4::Report sent{65535, 123, v4::connected, 0x0a0001f0, -123.25f, 60000, 2, 4, 2, 13};
  uint8_t data[v4::report_size];
  sent.temperature_raw = -240;
  sent.die_x10 = 327;
  sent.total_mcf = v4::max_mcf;
  sent.battery_mv = 3800;
  sent.calibrations = 3;
  v4::pack(sent, data);
  v4::Report decoded{};
  assert(v4::unpack(data, sizeof(data), decoded));
  assert(decoded.seq == sent.seq && decoded.ack == sent.ack && decoded.mode == sent.mode);
  assert(decoded.ip == sent.ip && decoded.turns == sent.turns && decoded.samples == sent.samples);
  assert(decoded.rejected == 2 && decoded.gaps == 4 && decoded.axes == 2 && decoded.wakes == 13);
  assert(decoded.temperature_c() == -5.0f && decoded.die_x10 == 327);
  assert(decoded.supports_meter && decoded.total_mcf == v4::max_mcf);
  assert(decoded.battery_mv == 3800 && decoded.calibrations == 3);
  uint8_t temp[v4::temperature_size];
  memcpy(temp, data, sizeof temp - 2);
  auto tail = temp + sizeof temp - 2;
  h2o__pu16(&tail, h2o_crc16(temp, sizeof temp - 2));
  assert(v4::unpack(temp, sizeof temp, decoded) && !decoded.supports_meter);
  assert(decoded.die_x10 == 327 && decoded.total_mcf == H2O_I64_NONE);
  uint8_t old[v4::legacy_report_size];
  memcpy(old, data, sizeof old - 2);
  auto end = old + sizeof old - 2;
  h2o__pu16(&end, h2o_crc16(old, sizeof old - 2));
  assert(v4::unpack(old, sizeof old, decoded));
  assert(h2o_f32_is_none(decoded.temperature_c()) && decoded.die_x10 == INT16_MIN);
  assert(!v4::unpack(data, sizeof data - 1, decoded));
  H2oReport production{};
  assert(!h2o_unpack_report(data, sizeof(data), &production));
  for (auto &byte : data) {
    byte ^= 1;
    assert(!v4::unpack(data, sizeof(data), decoded));
    byte ^= 1;
  }
  uint8_t response[v4::reply_size];
  v4::reply(sent.seq, {42, v4::start}, response);
  v4::Request request{};
  uint8_t reading[v4::reading_size];
  for (uint64_t amount : {uint64_t(0), v4::max_mcf, v4::max_mcf+1}) {
    v4::reading_reply(44, {55, v4::reading, amount}, reading);
    assert(v4::decode(reading, sizeof reading, 44, request) == (amount <= v4::max_mcf));
    assert(request.mcf == amount);
    reading[12] ^= 1;
    assert(!v4::decode(reading, sizeof reading, 44, request));
  }
  assert(v4::decode(response, sizeof(response), sent.seq, request));
  assert(request.token == 42 && request.command == v4::start);
  assert(!v4::decode(response, sizeof(response), 0, request));
  assert(!v4::decode(response, sizeof(response) - 1, sent.seq, request));
  response[4] = 1;
  response[5] = 0;
  auto crc = response + sizeof(response) - 2;
  h2o__pu16(&crc, h2o_crc16(response, sizeof(response) - 2));
  assert(!v4::decode(response, sizeof(response), sent.seq, request));
  H2oReply legacy{};
  legacy.dev_req_id = 42;
  uint8_t other[H2O_REPLY_LEN];
  for (int target = 0; target <= 1; ++target) {
    legacy.sensor_id = target;
    assert(h2o_pack_reply(&legacy, other, sizeof(other)) == sizeof(other));
    assert(!v4::decode(other, sizeof(other), sent.seq, request));
  }
  v4::reply(0, {0, v4::start}, response);
  assert(!v4::decode(response, sizeof(response), 0, request));
  v4::reply(0, {78, v4::stop}, response);
  assert(v4::decode(response, sizeof(response), 0, request) && request.command == v4::stop);
}
