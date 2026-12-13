#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

// Minimal SX1262 driver for the H2ODometer sensor: configure LoRa, transmit one
// packet, receive one with a timeout, and enter cold sleep before the ESP32
// deep-sleeps. Tailored to the Heltec WiFi LoRa 32 V3 wiring and the project's
// SF8 / 500 kHz / 915 MHz link (must match the base, see sx1276_bw500.h).
//
// Register values follow the SX1262 datasheet; the exact PA/TX settings are
// pending on-hardware validation (noted at each call site).

typedef struct {
  gpio_num_t sck, mosi, miso, nss, rst, busy, dio1;
  uint32_t frequency_hz;  // 915000000
  uint8_t spreading_factor;  // 8
  uint8_t bandwidth;         // SX1262 code: 0x06 = 500 kHz
  uint8_t coding_rate;       // 0x01 = 4/5
  uint8_t preamble;          // 8
  int8_t tx_power_dbm;       // 17
  uint8_t sync_word_msb, sync_word_lsb;  // 0x14 0x24 (public), 0x12-style matched to base
} sx1262_config_t;

// Heltec WiFi LoRa 32 V3 defaults (from the ESPHome sensor.yaml pin map).
static inline sx1262_config_t sx1262_default_config(void) {
  sx1262_config_t c = {
      .sck = GPIO_NUM_9, .mosi = GPIO_NUM_10, .miso = GPIO_NUM_11, .nss = GPIO_NUM_8,
      .rst = GPIO_NUM_12, .busy = GPIO_NUM_13, .dio1 = GPIO_NUM_14,
      .frequency_hz = 915000000u, .spreading_factor = 8, .bandwidth = 0x06,
      .coding_rate = 0x01, .preamble = 8, .tx_power_dbm = 17,
      .sync_word_msb = 0x14, .sync_word_lsb = 0x24,
  };
  return c;
}

// Bring up SPI + the radio and apply the LoRa configuration. Returns false on a
// SPI/BUSY timeout. Call once per wake (the ESP32 reboots from deep sleep).
bool sx1262_begin(const sx1262_config_t *cfg);

// Transmit one packet, blocking until TX-done or `timeout_ms`. Returns false on
// timeout.
bool sx1262_transmit(const uint8_t *data, uint8_t len, uint32_t timeout_ms);

// Receive one packet into `buf` (<= cap), blocking until a packet or
// `timeout_ms`. Returns the length received, 0 on timeout. rssi/snr optional.
int sx1262_receive(uint8_t *buf, int cap, uint32_t timeout_ms, float *rssi, float *snr);

// Put the radio in cold sleep (~0.6 uA, config lost) before ESP32 deep sleep.
void sx1262_sleep_cold(void);

#ifdef __cplusplus
}
#endif
