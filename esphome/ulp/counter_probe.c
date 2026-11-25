#include <stdint.h>
#include "phase_tracker.h"
#include "ulp_riscv_i2c_ulp_core.h"
#include "ulp_riscv_utils.h"
// Isolated bench probe; each wake triggers a measurement and reads all axes.
uint32_t probe_attempts, probe_success, probe_last_error;
uint32_t probe_x, probe_y, probe_z;
UlpPhaseTracker tracker;
UlpPhaseTracker synthetic_tracker;
uint32_t synthetic_index;
static const int16_t synthetic_x[16] = {10000,9239,7071,3827,0,-3827,-7071,-9239,-10000,-9239,-7071,-3827,0,3827,7071,9239};
static const int16_t synthetic_y[16] = {0,3827,7071,9239,10000,9239,7071,3827,0,-3827,-7071,-9239,-10000,-9239,-7071,-3827};
int main(void) {
  uint8_t command = 0x01, data[7] = {0};
  synthetic_tracker.radius_a = 10000;
  synthetic_tracker.radius_b = 10000;
  ulp_track_sample(&synthetic_tracker, synthetic_x[synthetic_index & 15], synthetic_y[synthetic_index & 15]);
  synthetic_index++;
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
    if (!tracker.radius_a) { tracker.center_a=131072; tracker.center_b=131072; tracker.radius_a=8000; tracker.radius_b=8000; }
    ulp_track_sample(&tracker, (int32_t)probe_x, (int32_t)probe_y);
    probe_success++;
  }
  return 0;
}
