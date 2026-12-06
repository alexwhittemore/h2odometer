#pragma once
// Semtech errata fix for LoRa at 500 kHz bandwidth, which ESPHome's sx126x
// driver does not apply. Call it once from on_boot at a priority below 400, after
// the radio's setup. The setting survives mode changes and is lost only on a
// radio reset or cold sleep, after which the next boot runs setup again.
//
// The driver class is `final` and its register access is protected, so this
// reaches it through explicit template instantiation, which C++ exempts from
// access checks.

#include <cstdint>

#include "esphome/components/sx126x/sx126x.h"

namespace lora_bw500 {

template <typename Tag, typename Tag::type Member> struct Expose {
  friend typename Tag::type get(Tag) { return Member; }
};

}  // namespace lora_bw500

namespace lora_bw500 {
struct Sx126xWrite {
  using type = void (esphome::sx126x::SX126x::*)(uint16_t, uint8_t *, uint8_t);
  friend type get(Sx126xWrite);
};
struct Sx126xRead {
  using type = void (esphome::sx126x::SX126x::*)(uint16_t, uint8_t *, uint8_t);
  friend type get(Sx126xRead);
};
template struct Expose<Sx126xWrite, &esphome::sx126x::SX126x::write_register_>;
template struct Expose<Sx126xRead, &esphome::sx126x::SX126x::read_register_>;
}  // namespace lora_bw500

// SX1261/2 datasheet section 15.1, "Modulation quality with 500 kHz LoRa
// bandwidth": clear bit 2 of register 0x0889 before transmitting at BW500,
// or the receiver sees degraded modulation. Returns the register's new value.
inline uint8_t sx1262_apply_bw500_fix(esphome::sx126x::SX126x *radio) {
  uint8_t value = 0;
  (radio->*get(lora_bw500::Sx126xRead{}))(0x0889, &value, 1);
  value &= uint8_t(~0x04);
  (radio->*get(lora_bw500::Sx126xWrite{}))(0x0889, &value, 1);
  uint8_t check = 0xFF;
  (radio->*get(lora_bw500::Sx126xRead{}))(0x0889, &check, 1);
  return check;
}
