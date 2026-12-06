#pragma once
// Semtech errata fix for LoRa at 500 kHz bandwidth, which ESPHome's sx127x
// driver does not apply. Call it once from on_boot at a priority below 400, after
// the radio's setup. The setting survives mode changes and is lost only on a
// radio reset or cold sleep, after which the next boot runs setup again.
//
// The driver class is `final` and its register access is protected, so this
// reaches it through explicit template instantiation, which C++ exempts from
// access checks.

#include <cstdint>

#include "esphome/components/sx127x/sx127x.h"

namespace lora_bw500 {

template <typename Tag, typename Tag::type Member> struct Expose {
  friend typename Tag::type get(Tag) { return Member; }
};

}  // namespace lora_bw500

namespace lora_bw500 {
struct Sx127xWrite {
  using type = void (esphome::sx127x::SX127x::*)(uint8_t, uint8_t);
  friend type get(Sx127xWrite);
};
struct Sx127xRead {
  using type = uint8_t (esphome::sx127x::SX127x::*)(uint8_t);
  friend type get(Sx127xRead);
};
template struct Expose<Sx127xWrite, &esphome::sx127x::SX127x::write_register_>;
template struct Expose<Sx127xRead, &esphome::sx127x::SX127x::read_register_>;
}  // namespace lora_bw500

// SX1276/77/78/79 errata note section 2.1, "Sensitivity optimization with a
// 500 kHz bandwidth": between 862 and 1020 MHz, set register 0x36 to 0x02 and
// 0x3A to 0x64. Returns both registers read back, 0x36 in the high byte.
inline uint16_t sx1276_apply_bw500_fix(esphome::sx127x::SX127x *radio) {
  radio->set_mode_standby();
  (radio->*get(lora_bw500::Sx127xWrite{}))(0x36, 0x02);
  (radio->*get(lora_bw500::Sx127xWrite{}))(0x3A, 0x64);
  const uint16_t check = uint16_t((radio->*get(lora_bw500::Sx127xRead{}))(0x36)) << 8 |
                         (radio->*get(lora_bw500::Sx127xRead{}))(0x3A);
  radio->set_mode_rx();
  return check;
}
