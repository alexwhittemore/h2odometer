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
#define MMC_REG_TOUT 0x07
#define MMC_REG_STATUS 0x08
#define MMC_CTRL0_TM_T 0x02
#define MMC_STATUS_T_DONE 0x02
#define MMC_REG_CTRL0 0x09
#define MMC_REG_CTRL1 0x0A
#define MMC_CTRL0_TM_M 0x01
// BW[1:0] = 01: 200 Hz bandwidth, 4 ms conversion. This fits well inside the
// 10 ms sample period with lower noise than the 400/800 Hz settings.
#define MMC_CTRL1_BW_200HZ 0x01

// Adaptive sampling. The ULP timer keeps waking at ~100 Hz (cheap), but a
// magnetometer measurement (the costly ~4 ms conversion) is only triggered on
// "active" wakes. While the disc is turning we sample every wake (full rate);
// once it has been still we gate to every Nth wake, which cuts the magnetometer
// duty ~Nx and drops the deep-sleep floor. A stationary disc cannot alias, and
// the first movement snaps the rate back to full before the disc speeds up.
//   ULP_IDLE_DIVIDER: still-disc sample interval in wakes (5 => ~20 Hz).
//   ULP_FAST_HOLD: wakes to stay at full rate after the last movement (~3 s).
// Note: auto_cal.h's disturbance/still timers are sample-count based, so they
// run ULP_IDLE_DIVIDER x slower while idle; a sharp bump still trips a rejection
// and returns to full rate, so only slow drifts are affected.
#define ULP_IDLE_DIVIDER 5u
#define ULP_FAST_HOLD 300u

// Wake-on-flow: once the CPU idle-arms us (see shared_counter.h), wake the main
// processor when the disc has turned this far (q16; 65536 = one turn) from the
// armed baseline. Half a turn matches the CPU's "flowing" threshold and sits far
// above per-sample noise -- the phase tracker rejects >1/4-turn jumps and
// deadbands deltas <157, so a bump cannot accumulate here; only real rotation
// trips it. Tunable on the meter: lower = react sooner, higher = more margin.
#define ULP_WAKE_TURNS_Q16 32768

// Keep the ULP the only RTC-I2C bus owner. Finish the temperature
// transaction between reading XYZ and starting the next magnetic conversion.
static uint32_t read_temperature(void) {
  uint8_t command = MMC_CTRL0_TM_T;
  ulp_riscv_i2c_master_set_slave_reg_addr(MMC_REG_CTRL0);
  if (ulp_riscv_i2c_master_write_to_device(&command, 1)) return MMC_TEMP_FAILED;
  for (unsigned i = 0; i < 10; ++i) {
    uint8_t value = 0;
    ulp_riscv_delay_cycles(500 * ULP_RISCV_CYCLES_PER_US);
    ulp_riscv_i2c_master_set_slave_reg_addr(MMC_REG_STATUS);
    if (ulp_riscv_i2c_master_read_from_device(&value, 1)) break;
    if (value & MMC_STATUS_T_DONE) {
      ulp_riscv_i2c_master_set_slave_reg_addr(MMC_REG_TOUT);
      if (ulp_riscv_i2c_master_read_from_device(&value, 1)) break;
      return value;
    }
  }
  return MMC_TEMP_FAILED;
}

volatile UlpCounterState counter;
volatile uint32_t counter_busy;
uint32_t bandwidth_configured;
uint32_t measurement_pending;
uint32_t fast_hold;  // >0: sample every wake; 0: gate to the idle rate

int main(void) {
  uint8_t data[7] = {0};
  counter_busy = 1;
  __asm__ __volatile__("" ::: "memory");
  int error = 0;
  int have_sample = 0;

  // Only gate the rate once we are locked onto a calibrated, tracking disc.
  // While learning or unlocked we always sample at full rate.
  UlpCounterState *s = (UlpCounterState *)&counter;
  int locked = counter.enabled && s->autocal.mode != ULP_AC_LEARNING && s->tracker.phase_valid;
  int active;
  // force_rate is 0 in every normal build (the CPU never writes it unless the
  // WATER_POWER_TEST firmware is running), so this is a pass-through there.
  if (counter.force_rate == 1u)
    active = 1;  // full rate, regardless of lock/movement
  else if (counter.force_rate == 2u)
    active = (counter.wakes % ULP_IDLE_DIVIDER) == 0u;  // forced idle (gated) rate
  else
    active = !locked || fast_hold > 0 || (counter.wakes % ULP_IDLE_DIVIDER) == 0u;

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

  if (counter.temperature == MMC_TEMP_REQUEST)
    counter.temperature = error ? MMC_TEMP_FAILED : read_temperature();

  // Start the next conversion on active wakes so it completes during the sleep.
  if (active && bandwidth_configured && !error) {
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
    if (counter.enabled) {
      // Counting, disturbance detection and relearning: see auto_cal.h.
      const int32_t raw[3] = {(int32_t)s->raw[0], (int32_t)s->raw[1], (int32_t)s->raw[2]};
      const int64_t turns_before = s->tracker.turns_q16;
      ulp_ac_step(&s->autocal, &s->tracker, ulp_counter_active_valid(s), s->axis_a, s->axis_b, s->direction,
                  &s->forward_high_q16, raw);
      // Any disc movement, a lost lock, or (re)learning returns to full rate.
      if (s->tracker.turns_q16 != turns_before || s->autocal.mode == ULP_AC_LEARNING || !s->tracker.phase_valid ||
          s->tracker.reject_run)
        fast_hold = ULP_FAST_HOLD;
      // Wake-on-flow: if the CPU armed us before an idle sleep, wake it as soon
      // as the disc has turned far enough that a new flow is under way. One-shot.
      if (s->wake_enabled && s->tracker.phase_valid) {
        int64_t moved = s->tracker.turns_q16 - s->wake_baseline_q16;
        if (moved < 0) moved = -moved;
        if (moved >= ULP_WAKE_TURNS_Q16) {
          s->wake_enabled = 0;
          ulp_riscv_wakeup_main_processor();
        }
      }
    } else {
      fast_hold = ULP_FAST_HOLD;  // not counting yet: stay responsive
    }
  } else if (error) {
    // A missed measurement is a gap: bridged briefly, like a rejected sample.
    ulp_track_gap(&s->tracker);
    fast_hold = ULP_FAST_HOLD;  // reacquire at full rate
  }
  if (fast_hold > 0) fast_hold--;
  __asm__ __volatile__("" ::: "memory");
  counter.sequence++;
  __asm__ __volatile__("" ::: "memory");
  counter_busy = 0;
  return 0;
}
