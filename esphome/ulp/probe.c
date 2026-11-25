#include <stdint.h>
#include "ulp_riscv_i2c_ulp_core.h"
#include "ulp_riscv_utils.h"
// Isolated bench probe; each wake triggers a measurement and reads all axes.
uint32_t probe_attempts, probe_success, probe_last_error;
uint32_t probe_x, probe_y, probe_z;
int main(void) {
  uint8_t command = 0x01, data[7] = {0};
  ulp_riscv_i2c_master_set_slave_reg_addr(0x09);
  int error = ulp_riscv_i2c_master_write_to_device(&command, 1);
  if (error == 0) {
    ulp_riscv_delay_us(10000);
    ulp_riscv_i2c_master_set_slave_reg_addr(0x00);
    error = ulp_riscv_i2c_master_read_from_device(data, 7);
  }
  probe_attempts++; probe_last_error = error;
  if (error == 0) {
    probe_x = ((uint32_t)data[0] << 10) | ((uint32_t)data[1] << 2) | ((data[6] >> 6) & 3);
    probe_y = ((uint32_t)data[2] << 10) | ((uint32_t)data[3] << 2) | ((data[6] >> 4) & 3);
    probe_z = ((uint32_t)data[4] << 10) | ((uint32_t)data[5] << 2) | ((data[6] >> 2) & 3);
    probe_success++;
  }
  return 0;
}
