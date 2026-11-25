#include <stdint.h>
#include "shared_counter.h"
#include "ulp_riscv_i2c_ulp_core.h"
#include "ulp_riscv_utils.h"

// Pipelined MMC5983MA sampling. Each ULP wake reads the measurement that was
// triggered on the previous wake, then triggers the next one and halts. The
// sensor converts while the ULP sleeps, so the ULP never busy-waits and the
// sample instants are spaced by the ULP timer period plus this program's
// (nearly constant) run time. The main CPU trims the timer period so the
// spacing is ULP_TARGET_PERIOD_US (see ulp_runtime.h).

#define MMC_REG_XOUT0 0x00
#define MMC_REG_CTRL0 0x09
#define MMC_REG_CTRL1 0x0A
#define MMC_CTRL0_TM_M 0x01
// BW[1:0] = 01: 200 Hz bandwidth, 4 ms conversion. This fits well inside the
// 10 ms sample period with lower noise than the 400/800 Hz settings.
#define MMC_CTRL1_BW_200HZ 0x01

volatile UlpCounterState counter;
volatile uint32_t counter_busy;
uint32_t bandwidth_configured;
uint32_t measurement_pending;

int main(void) {
  uint8_t data[7] = {0};
  counter_busy = 1;
  __asm__ __volatile__("" ::: "memory");
  int error = 0;
  int have_sample = 0;

  if (!bandwidth_configured) {
    uint8_t bandwidth = MMC_CTRL1_BW_200HZ;
    ulp_riscv_i2c_master_set_slave_reg_addr(MMC_REG_CTRL1);
    error = ulp_riscv_i2c_master_write_to_device(&bandwidth, 1);
    if (!error) bandwidth_configured = 1;
    measurement_pending = 0;
  } else if (measurement_pending) {
    // X/Y/Z (0x00-0x06). The 4 ms conversion always finishes before the
    // next wake, so the status register is not polled. (Meas_M_Done reads 0
    // when burst-read after the data on this part, so it cannot be used here.)
    ulp_riscv_i2c_master_set_slave_reg_addr(MMC_REG_XOUT0);
    error = ulp_riscv_i2c_master_read_from_device(data, 7);
    have_sample = 1;
  }

  // Start the next conversion now so it completes during the ULP's sleep.
  if (bandwidth_configured && !error) {
    uint8_t command = MMC_CTRL0_TM_M;
    ulp_riscv_i2c_master_set_slave_reg_addr(MMC_REG_CTRL0);
    int trigger_error = ulp_riscv_i2c_master_write_to_device(&command, 1);
    measurement_pending = trigger_error == 0;
    if (trigger_error && !error) error = trigger_error;
  } else {
    measurement_pending = 0;
  }

  counter.sequence++;
  __asm__ __volatile__("" ::: "memory");
  counter.wakes++;
  if (have_sample || error) {
    counter.attempts++;
    counter.last_error = (uint32_t)error;
  }
  if (have_sample && error == 0) {
    counter.raw[0] = ((uint32_t)data[0] << 10) | ((uint32_t)data[1] << 2) | ((data[6] >> 6) & 3);
    counter.raw[1] = ((uint32_t)data[2] << 10) | ((uint32_t)data[3] << 2) | ((data[6] >> 4) & 3);
    counter.raw[2] = ((uint32_t)data[4] << 10) | ((uint32_t)data[5] << 2) | ((data[6] >> 2) & 3);
    counter.successes++;
    int a = counter.axis_a, b = counter.axis_b;
    if (counter.enabled && a >= 0 && a < 3 && b >= 0 && b < 3 && a != b) {
      ulp_track_sample((UlpPhaseTracker *)&counter.tracker, (int32_t)counter.raw[a], (int32_t)counter.raw[b]);
      if (counter.direction == 1 || counter.direction == -1) {
        int64_t forward = counter.tracker.turns_q16 * counter.direction;
        if (forward > counter.forward_high_q16) counter.forward_high_q16 = forward;
      }
    }
  } else if (error) {
    // Do not bridge a missed measurement as if its phase were known.
    counter.tracker.phase_valid = 0;
  }
  __asm__ __volatile__("" ::: "memory");
  counter.sequence++;
  __asm__ __volatile__("" ::: "memory");
  counter_busy = 0;
  return 0;
}
