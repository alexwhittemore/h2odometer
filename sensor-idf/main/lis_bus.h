#pragma once
#include <stdint.h>
// RTC I2C cannot map to GPIO4/6. Both processors use the same open-drain
// bus, serialized by the mailbox. No clock stretching on LIS2MDL.
#ifdef __riscv
#include "ulp_riscv_gpio.h"
#define SDA(v) ulp_riscv_gpio_output_level(GPIO_NUM_4, (v))
#define SCL(v) ulp_riscv_gpio_output_level(GPIO_NUM_6, (v))
#define LEVEL() ulp_riscv_gpio_get_level(GPIO_NUM_4)
#define HALF() __asm__ volatile("nop; nop; nop; nop; nop; nop; nop; nop;" ::: "memory")
#else
#include "driver/rtc_io.h"
#include "esp_rom_sys.h"
#define SDA(v) rtc_gpio_set_level(GPIO_NUM_4, (v))
#define SCL(v) rtc_gpio_set_level(GPIO_NUM_6, (v))
#define LEVEL() rtc_gpio_get_level(GPIO_NUM_4)
#define HALF() esp_rom_delay_us(2)
#endif

static void lis_start(void) {
  SDA(1); HALF(); SCL(1); HALF(); SDA(0); HALF(); SCL(0);
}
static void lis_stop(void) {
  SDA(0); HALF(); SCL(1); HALF(); SDA(1); HALF();
}
static int lis_bit(int high) {
  SDA(high); HALF(); SCL(1); HALF();
  int bit = LEVEL();
  SCL(0);
  return bit;
}
static int lis_send(uint8_t byte) {
  for (int n=7; n>=0; --n) lis_bit((byte>>n)&1);
  return !lis_bit(1);
}
static int lis_transfer(uint8_t reg, uint8_t *buf, int size, int read_op) {
  lis_start();
  int ok = lis_send(0x3c) && lis_send(reg);
  if (read_op && ok) {
    lis_start();
    ok = lis_send(0x3d);
  }
  for (int j=0; ok && j<size; ++j) {
    if (read_op) {
      uint8_t byte = 0;
      for (int n=0; n<8; ++n) byte = (byte<<1) | lis_bit(1);
      buf[j] = byte;
      lis_bit(j+1 == size);
    } else ok = lis_send(buf[j]);
  }
  lis_stop();
  return ok;
}
static int lis_write(uint8_t reg, uint8_t value) {
  return lis_transfer(reg, &value, 1, 0);
}
static int lis_xyz_mode(void) {
  uint8_t zero[6] = {0};
  return lis_write(0x62, 0) && lis_write(0x63, 0) &&
         lis_transfer(0x45, zero, 6, 0) && lis_write(0x61, 1) &&
         lis_write(0x60, 0x8c) && lis_write(0x62, 0x11); // BDU + DRDY
}
#undef SDA
#undef SCL
#undef LEVEL
#undef HALF
