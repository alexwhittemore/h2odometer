#include "lis_shared.h"
#include "lis_bus.h"
#include "ulp_riscv_utils.h"

volatile LisShared lis;

// Compare to a fixed reference, not the previous sample, so slow motion
// accumulates. Thresholds are in LIS counts (0.15 uT).
static int arm(uint8_t *xyz) {
  return lis_write(0x62, 0) && lis_transfer(0x45, xyz, 6, 0) &&
         lis_write(0x61, 0x09) && lis_write(0x60, 0x94) &&
         lis_write(0x65, 32) && lis_write(0x66, 0);
}

static int service(LisShared *s) {
  if (s->settling) {
    if (--s->settling) return 1;
    ulp_riscv_timer_stop();
    // Give the low-pass filter time to settle after offset and ODR changes.
    uint8_t flags;
    if (!lis_write(0x63, 0xe7) || !lis_transfer(0x64, &flags, 1, 1) ||
        !lis_write(0x62, 0x40)) {
      lis_xyz_mode();
      return 0;
    }
    s->idle = 1;
    return 1;
  }
  if (s->idle) {
    uint8_t flags;
    if (!lis_transfer(0x64, &flags, 1, 1) || !lis_xyz_mode()) return 0;
    s->idle = 0;
    s->quiet = 0;
    s->discard = 2;
    ++s->wakes;
    ulp_riscv_wakeup_main_processor();
    return 1;
  }
  uint8_t xyz[6];
  if (!lis_transfer(0x68, xyz, 6, 1)) return 0;
  if (s->discard) { --s->discard; return 1; }
  int32_t raw[3];
  int changed = !s->samples, clipped = 0;
  for (int i=0;i<3;++i) {
    const int32_t v = (int16_t)(xyz[2*i] | (xyz[2*i+1]<<8));
    s->last[i] = v;
    if (s->continuous) s->history[s->samples % 64][i] = v;
    if (ulp_abs32(v - s->anchor[i]) >= 16) changed = 1;
    if (ulp_abs32(v) > 5333) clipped = 1;
    // Convert to the fixed point units of the common V3 phase tracker.
    raw[i] = 131072 + (v*3072 + (v<0 ? -62 : 62))/125;
  }
  __asm__ volatile("" ::: "memory");
  ++s->samples;
  if (clipped) {
    ++s->clipped;
    ulp_track_gap(&s->phase);
  } else {
    ulp_ac_step(&s->learning, &s->phase, s->valid, s->axis_a, s->axis_b,
                s->direction, &s->high, raw);
  }
  if (changed) {
    for (int i=0;i<3;++i) s->anchor[i] = s->last[i];
    s->quiet = 0;
  } else if (++s->quiet >= 200 && !s->continuous) {
    if (!arm(xyz)) {
      lis_xyz_mode();
      return 0;
    }
    // arm() disconnects DRDY. Time the filter settling independently.
    s->settling = 60;
    ulp_riscv_timer_resume();
  }
  return 1;
}

int main(void) {
  ulp_riscv_gpio_init(GPIO_NUM_3);
  // Clear the RTC latch even on a spurious or paused wake. A still-high
  // DRDY level must be serviced again once the CPU releases the bus.
  if (!lis.settling && !ulp_riscv_gpio_get_level(GPIO_NUM_3)) {
    ulp_riscv_gpio_wakeup_clear();
    return 0;
  }
  lis.busy = 1;
  __asm__ volatile("" ::: "memory");
  if (!lis.paused && !service((LisShared *)&lis)) {
    ++lis.errors;
    ulp_track_gap((UlpPhaseTracker *)&lis.phase);
  }
  __asm__ volatile("" ::: "memory");
  ulp_riscv_gpio_wakeup_clear();
  lis.busy = 0;

  return 0;
}
