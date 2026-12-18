#include "sx1262.h"

#include <string.h>

#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "sx1262";

// SX1262 command opcodes (datasheet section 13).
enum {
  OP_SET_SLEEP = 0x84, OP_SET_STANDBY = 0x80, OP_SET_TX = 0x83, OP_SET_RX = 0x82,
  OP_SET_RF_FREQ = 0x86, OP_SET_PACKET_TYPE = 0x8A, OP_SET_TX_PARAMS = 0x8E,
  OP_SET_PA_CONFIG = 0x95, OP_SET_MOD_PARAMS = 0x8B, OP_SET_PACKET_PARAMS = 0x8C,
  OP_SET_BUF_BASE = 0x8F, OP_WRITE_BUFFER = 0x0E, OP_READ_BUFFER = 0x1E,
  OP_WRITE_REG = 0x0D, OP_READ_REG = 0x1D, OP_SET_DIO_IRQ = 0x08,
  OP_GET_IRQ = 0x12, OP_CLR_IRQ = 0x02, OP_SET_DIO2_RF = 0x9D,
  OP_SET_DIO3_TCXO = 0x97, OP_CALIBRATE = 0x89, OP_GET_RX_BUF_STATUS = 0x13,
  OP_GET_PKT_STATUS = 0x14,
};
// IRQ bits
enum { IRQ_TX_DONE = 0x0001, IRQ_RX_DONE = 0x0002, IRQ_TIMEOUT = 0x0200, IRQ_CRC_ERR = 0x0040 };
// LoRa sync word registers.
enum { REG_LORA_SYNC_MSB = 0x0740, REG_LORA_SYNC_LSB = 0x0741, REG_TX_CLAMP = 0x08D8, REG_BW500_ERRATA = 0x0889 };

static spi_device_handle_t s_spi;
static sx1262_config_t s_cfg;

static bool busy_wait(uint32_t timeout_ms) {
  int64_t t0 = esp_timer_get_time();
  while (gpio_get_level(s_cfg.busy)) {
    if ((esp_timer_get_time() - t0) > (int64_t)timeout_ms * 1000) {
      ESP_LOGW(TAG, "BUSY stuck high");
      return false;
    }
    esp_rom_delay_us(20);
  }
  return true;
}

static void xfer(const uint8_t *tx, uint8_t *rx, size_t n) {
  spi_transaction_t t = {0};
  t.length = n * 8;
  t.tx_buffer = tx;
  t.rx_buffer = rx;
  spi_device_polling_transmit(s_spi, &t);
}

// Command with parameters (no response).
static void cmd(uint8_t op, const uint8_t *params, size_t n) {
  busy_wait(100);
  uint8_t buf[20];
  buf[0] = op;
  if (n) memcpy(buf + 1, params, n);
  xfer(buf, NULL, 1 + n);
}

// Command that returns `n` response bytes after the 1-byte status.
static void cmd_read(uint8_t op, uint8_t *resp, size_t n) {
  busy_wait(100);
  uint8_t tx[20] = {0}, rx[20] = {0};
  tx[0] = op;
  xfer(tx, rx, 2 + n);  // op, status, response...
  memcpy(resp, rx + 2, n);
}

static void write_reg(uint16_t addr, const uint8_t *data, size_t n) {
  busy_wait(100);
  uint8_t buf[20];
  buf[0] = OP_WRITE_REG;
  buf[1] = (uint8_t)(addr >> 8);
  buf[2] = (uint8_t)addr;
  memcpy(buf + 3, data, n);
  xfer(buf, NULL, 3 + n);
}

static void read_reg(uint16_t addr, uint8_t *data, size_t n) {
  busy_wait(100);
  uint8_t tx[20] = {0}, rx[20] = {0};
  tx[0] = OP_READ_REG;
  tx[1] = (uint8_t)(addr >> 8);
  tx[2] = (uint8_t)addr;
  xfer(tx, rx, 4 + n);  // op, addr(2), status, data...
  memcpy(data, rx + 4, n);
}

static uint16_t get_irq(void) {
  uint8_t r[2] = {0};
  cmd_read(OP_GET_IRQ, r, 2);
  return (uint16_t)((r[0] << 8) | r[1]);
}

static void clear_irq(uint16_t mask) {
  uint8_t p[2] = {(uint8_t)(mask >> 8), (uint8_t)mask};
  cmd(OP_CLR_IRQ, p, 2);
}

static void set_standby_rc(void) { uint8_t p = 0x00; cmd(OP_SET_STANDBY, &p, 1); }

static void set_packet_params(uint8_t payload_len) {
  uint8_t p[9] = {
      (uint8_t)(s_cfg.preamble >> 8), (uint8_t)s_cfg.preamble,  // preamble length
      0x00,                                                      // variable-length (explicit) header
      payload_len,                                               // payload length
      0x01,                                                      // CRC on
      0x00,                                                      // standard IQ
      0, 0, 0};
  cmd(OP_SET_PACKET_PARAMS, p, 6);
}

bool sx1262_begin(const sx1262_config_t *cfg) {
  s_cfg = *cfg;

  gpio_config_t in = {.pin_bit_mask = 1ULL << s_cfg.busy, .mode = GPIO_MODE_INPUT};
  gpio_config(&in);
  gpio_config_t out = {.pin_bit_mask = 1ULL << s_cfg.rst, .mode = GPIO_MODE_OUTPUT};
  gpio_config(&out);

  spi_bus_config_t bus = {
      .mosi_io_num = s_cfg.mosi, .miso_io_num = s_cfg.miso, .sclk_io_num = s_cfg.sck,
      .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 256};
  if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;
  spi_device_interface_config_t dev = {
      .clock_speed_hz = 8 * 1000 * 1000, .mode = 0, .spics_io_num = s_cfg.nss, .queue_size = 1};
  if (spi_bus_add_device(SPI2_HOST, &dev, &s_spi) != ESP_OK) return false;

  // Reset pulse.
  gpio_set_level(s_cfg.rst, 0);
  esp_rom_delay_us(2000);  // 2 ms rounds to zero ticks at 100 Hz
  gpio_set_level(s_cfg.rst, 1);
  esp_rom_delay_us(5000);
  if (!busy_wait(100)) return false;

  set_standby_rc();

  // Heltec V3 has a TCXO on DIO3 (1.8 V) and uses DIO2 as the RF switch.
  // TODO(bring-up): confirm TCXO voltage/startup delay on hardware.
  uint8_t tcxo[4] = {0x02 /*1.8V*/, 0x00, 0x01, 0x40 /*~5 ms @15.625us*/};
  cmd(OP_SET_DIO3_TCXO, tcxo, 4);
  uint8_t rf = 0x01;
  cmd(OP_SET_DIO2_RF, &rf, 1);

  uint8_t cal = 0x7F;  // calibrate all blocks after TCXO enable
  cmd(OP_CALIBRATE, &cal, 1);
  esp_rom_delay_us(5000);
  if (!busy_wait(100)) return false;

  uint8_t pt = 0x01;  // LoRa
  cmd(OP_SET_PACKET_TYPE, &pt, 1);

  uint32_t fr = (uint32_t)(((uint64_t)s_cfg.frequency_hz << 25) / 32000000ULL);
  uint8_t f[4] = {(uint8_t)(fr >> 24), (uint8_t)(fr >> 16), (uint8_t)(fr >> 8), (uint8_t)fr};
  cmd(OP_SET_RF_FREQ, f, 4);

  // +22 dBm PA config; actual output set by SET_TX_PARAMS. TODO(bring-up): the
  // Heltec V3 is a high-power SX1262; confirm PA + OCP for 17 dBm.
  uint8_t pa[4] = {0x04, 0x07, 0x00, 0x01};
  cmd(OP_SET_PA_CONFIG, pa, 4);
  uint8_t txp[2] = {(uint8_t)s_cfg.tx_power_dbm, 0x04 /*200us ramp*/};
  cmd(OP_SET_TX_PARAMS, txp, 2);

  uint8_t mod[4] = {s_cfg.spreading_factor, s_cfg.bandwidth, s_cfg.coding_rate, 0x00 /*LDRO off*/};
  cmd(OP_SET_MOD_PARAMS, mod, 4);

  // BW500 errata (datasheet 15.1): clear bit 2 of reg 0x0889 after mod params.
  uint8_t e = 0;
  read_reg(REG_BW500_ERRATA, &e, 1);
  e &= (uint8_t)~0x04;
  write_reg(REG_BW500_ERRATA, &e, 1);

  // LoRa sync word (0x12 on the SX1276 base maps to 0x1424 here).
  uint8_t sw[2] = {s_cfg.sync_word_msb, s_cfg.sync_word_lsb};
  write_reg(REG_LORA_SYNC_MSB, sw, 2);

  uint8_t base[2] = {0x00, 0x00};
  cmd(OP_SET_BUF_BASE, base, 2);

  set_packet_params(16);

  // Route TX/RX-done + timeout to DIO1.
  uint16_t mask = IRQ_TX_DONE | IRQ_RX_DONE | IRQ_TIMEOUT | IRQ_CRC_ERR;
  uint8_t irq[8] = {(uint8_t)(mask >> 8), (uint8_t)mask, (uint8_t)(mask >> 8), (uint8_t)mask, 0, 0, 0, 0};
  cmd(OP_SET_DIO_IRQ, irq, 8);

  ESP_LOGI(TAG, "configured: %.3f MHz SF%u BW=0x%02X CR=0x%02X %d dBm",
           s_cfg.frequency_hz / 1e6, s_cfg.spreading_factor, s_cfg.bandwidth, s_cfg.coding_rate, s_cfg.tx_power_dbm);
  return true;
}

bool sx1262_transmit(const uint8_t *data, uint8_t len, uint32_t timeout_ms) {
  set_standby_rc();
  set_packet_params(len);
  clear_irq(0xFFFF);
  busy_wait(100);
  uint8_t wb[2 + 255];
  wb[0] = OP_WRITE_BUFFER;
  wb[1] = 0x00;  // offset
  memcpy(wb + 2, data, len);
  xfer(wb, NULL, 2 + len);
  uint8_t tx[3] = {0x00, 0x00, 0x00};  // SET_TX timeout 0 = no HW timeout
  cmd(OP_SET_TX, tx, 3);

  int64_t t0 = esp_timer_get_time();
  while ((esp_timer_get_time() - t0) < (int64_t)timeout_ms * 1000) {
    if (gpio_get_level(s_cfg.dio1)) {
      uint16_t irq = get_irq();
      clear_irq(0xFFFF);
      if (irq & IRQ_TX_DONE) return true;
    }
    esp_rom_delay_us(200);
  }
  ESP_LOGW(TAG, "TX timeout");
  return false;
}

int sx1262_receive(uint8_t *buf, int cap, uint32_t timeout_ms, float *rssi, float *snr) {
  set_standby_rc();
  set_packet_params(255);
  clear_irq(0xFFFF);
  uint8_t rx[3] = {0x00, 0x00, 0x00};  // continuous until we stop; we poll with our own timeout
  cmd(OP_SET_RX, rx, 3);

  int64_t t0 = esp_timer_get_time();
  while ((esp_timer_get_time() - t0) < (int64_t)timeout_ms * 1000) {
    if (gpio_get_level(s_cfg.dio1)) {
      uint16_t irq = get_irq();
      clear_irq(0xFFFF);
      if (irq & IRQ_RX_DONE) {
        if (irq & IRQ_CRC_ERR) return 0;
        uint8_t st[2] = {0};
        cmd_read(OP_GET_RX_BUF_STATUS, st, 2);
        int len = st[0];
        uint8_t offset = st[1];
        if (len > cap) len = cap;
        busy_wait(100);
        uint8_t tb[3 + 255] = {0}, rb[3 + 255] = {0};
        tb[0] = OP_READ_BUFFER;
        tb[1] = offset;
        xfer(tb, rb, 3 + len);  // op, offset, status, data...
        memcpy(buf, rb + 3, len);
        if (rssi || snr) {
          uint8_t ps[3] = {0};
          cmd_read(OP_GET_PKT_STATUS, ps, 3);
          if (rssi) *rssi = -ps[0] / 2.0f;
          if (snr) *snr = (int8_t)ps[1] / 4.0f;
        }
        return len;
      }
    }
    esp_rom_delay_us(500);
  }
  return 0;
}

void sx1262_sleep_cold(void) {
  uint8_t p = 0x00;  // cold start, config not retained
  cmd(OP_SET_SLEEP, &p, 1);
}
