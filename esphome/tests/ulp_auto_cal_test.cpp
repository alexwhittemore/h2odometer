// Simulated removal, reinstallation and relearning (ulp/auto_cal.h with the
// main CPU's decision in ulp_calibration.h).
#include "../ulp_calibration.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>

static constexpr double PI = 3.14159265358979323846;

struct Vec { double x, y, z; };

// A meter loop as the sensor sees it: an offset plus an ellipse spanned by
// two orthogonal vectors (any orientation), with a little out-of-plane wobble.
struct Loop {
  Vec offset, u, v;
  Vec at(double turns) const {
    const double a = 2 * PI * turns, c = std::cos(a), s = std::sin(a), w = 0.2 * std::sin(2 * a);
    return {offset.x + u.x * c + v.x * s + w, offset.y + u.y * c + v.y * s - w, offset.z + u.z * c + v.z * s + w};
  }
};

struct Sim {
  UlpAutoCal ac{};
  UlpPhaseTracker active{};
  int axis_a = -1, axis_b = -1;
  int32_t direction = 0;
  int64_t forward_high = 0;
  unsigned seed = 1;
  double noise() {  // +/-0.05 uT
    seed = seed * 1103515245u + 12345u;
    return (double((seed >> 8) & 0xFFFF) / 65535.0 - 0.5) * 0.1;
  }
  bool valid() const { return axis_a >= 0 && axis_b >= 0 && axis_a != axis_b; }
  void sample(Vec f) {
    const int32_t raw[3] = {int32_t(std::lround(131072 + (f.x + noise()) * 163.84)),
                            int32_t(std::lround(131072 + (f.y + noise()) * 163.84)),
                            int32_t(std::lround(131072 + (f.z + noise()) * 163.84))};
    ulp_ac_step(&ac, &active, valid(), axis_a, axis_b, direction, &forward_high, raw);
  }
  void flow(const Loop &l, double from, double turns, int per_turn) {
    const int n = int(turns * per_turn);
    for (int i = 1; i <= n; ++i) sample(l.at(from + double(i) / per_turn));
  }
  void still(Vec f, int n) { for (int i = 0; i < n; ++i) sample(f); }
  // Straight-line handling motion between two fields.
  void move(Vec a, Vec b, int n) {
    for (int i = 1; i <= n; ++i) {
      const double t = double(i) / n;
      sample({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t});
    }
  }
  void load(const MeterCalibration &cal) {
    UlpPhaseTracker t{};
    assert(meter_to_ulp_calibration(cal, t));
    t.turns_q16 = active.turns_q16;
    active = t;
    axis_a = cal.axis_a; axis_b = cal.axis_b;
    int32_t center[3], radius[3];
    assert(meter_to_ulp_box(cal, center, radius));
    ulp_ac_set_box(&ac, center, radius);
    forward_high = active.turns_q16 * direction;
    ulp_ac_begin_tracking(&ac, active.turns_q16, forward_high);
  }
  // What the main CPU does when a candidate is ready.
  AutoRecalChoice promote() {
    AutoRecalChoice c{};
    assert(ac.ready_mask && auto_recal_choose(ac, active, valid(), c));
    if (!c.keep_old) {
      active = c.tracker;
      axis_a = c.cal.axis_a; axis_b = c.cal.axis_b;
      int32_t center[3], radius[3];
      assert(meter_to_ulp_box(c.cal, center, radius));
      ulp_ac_set_box(&ac, center, radius);
    }
    direction = 0;  // the volume calibration learns it again
    forward_high = 0;
    ulp_ac_begin_tracking(&ac, active.turns_q16, forward_high);
    return c;
  }
  double turns() const { return double(active.turns_q16) / 65536.0; }
};

static MeterCalibration manual_calibration(const Loop &l) {
  MeterAlgorithm m;
  m.start_calibration();
  for (int i = 0; i < 300; ++i) { const Vec f = l.at(i / 60.0); m.sample(float(f.x), float(f.y), float(f.z)); }
  assert(m.finish_calibration());
  return m.cal;
}

int main() {
  // Installed: the loop mostly in X/Y, 20 x 12 uT, on top of a 45 uT field.
  const Loop installed{{30, -25, 20}, {20, 0, 0}, {0, 12, 1}};
  Sim s;
  s.direction = 1;
  s.load(manual_calibration(installed));
  s.flow(installed, 0, 20, 50);
  assert(std::fabs(s.turns() - 20) < 0.05 && s.ac.mode == ULP_AC_TRACKING && s.ac.disturbances == 0);
  assert(s.forward_high == s.active.turns_q16);

  // Standing still (water off) for a long time: no counts, no disturbance.
  s.still(installed.at(20), 20000);
  assert(std::fabs(s.turns() - 20) < 0.05 && s.ac.disturbances == 0);

  // Lifted off the meter: the field swings through and away from the loop.
  // The disturbance is detected and anything counted meanwhile undone.
  const double before = s.turns();
  const Vec desk{-10, 35, -40};
  s.move(installed.at(20), installed.at(20.3), 20);  // a jolt along the loop
  s.move(installed.at(20.3), {60, 0, 30}, 100);
  s.move({60, 0, 30}, desk, 300);
  assert(s.ac.disturbances == 1 && s.ac.mode == ULP_AC_LEARNING);
  assert(std::fabs(s.turns() - before) < 0.35);
  assert(s.forward_high == s.ac.safe_forward_q16);
  const int64_t frozen_forward = s.forward_high;

  // On the desk while charging; water running at the meter is not seen.
  s.still(desk, 7000);
  assert(s.ac.settles == 1 && !s.ac.ready_mask);

  // Reinstalled rotated and a little shifted: the loop is now mostly in Y/Z.
  const Loop rotated{{22, -31, 14}, {0, -18, 3}, {1, 0, 13}};
  s.move(desk, rotated.at(0), 300);
  s.still(rotated.at(0), 6500);
  assert(s.ac.settles == 2 && !s.ac.ready_mask && s.forward_high == frozen_forward);
  const double learn_start = double(s.ac.learn_start_q16) / 65536.0;

  // Water runs: a candidate is ready within a few turns and promoted.
  s.flow(rotated, 0, 4, 50);
  assert(s.ac.ready_mask);
  AutoRecalChoice c = s.promote();
  assert(!c.keep_old && c.cal.axis_a == 1 && c.cal.axis_b == 2);
  const double credited = double(c.credited_q16) / 65536.0;
  std::printf("rotated reinstall: credited %.2f of 4 turns\n", std::fabs(credited));
  assert(std::fabs(credited) >= 2.5 && std::fabs(credited) <= 4.05);
  // Counting continues without a jump from the learned position.
  s.flow(rotated, 4, 10, 50);
  assert(s.ac.mode == ULP_AC_TRACKING && s.ac.disturbances == 1);
  assert(std::fabs(std::fabs(s.turns() - learn_start) - (std::fabs(credited) + 10)) < 0.1);

  // Bumped and put back exactly where it was: the old calibration is kept.
  const double before_bump = s.turns();
  s.move(rotated.at(14), {0, 0, 0}, 200);
  assert(s.ac.disturbances == 2 && s.ac.mode == ULP_AC_LEARNING);
  s.move({0, 0, 0}, rotated.at(14), 200);
  s.still(rotated.at(14), 6100);
  s.flow(rotated, 14, 5, 50);
  assert(s.ac.ready_mask);
  c = s.promote();
  assert(c.keep_old);
  std::printf("same-place reinstall: old calibration counted %.2f of 5 turns\n", std::fabs(s.turns() - before_bump));
  assert(std::fabs(std::fabs(s.turns() - before_bump) - 5) < 0.4);

  // Fast flow (10 gpm, ~13 samples per cycle) with no false disturbance.
  const double before_fast = s.turns();
  s.flow(rotated, 19, 200, 13);
  assert(s.ac.disturbances == 2 && std::fabs(std::fabs(s.turns() - before_fast) - 200) < 0.2);

  // Handled again with water running throughout: the box is first widened by
  // the handling, then re-armed, and the loop still gets learned.
  Sim h;
  h.direction = -1;
  h.load(manual_calibration(installed));
  h.move(installed.at(0), {80, 40, -30}, 200);
  assert(h.ac.mode == ULP_AC_LEARNING);
  h.move({80, 40, -30}, rotated.at(0), 200);
  h.flow(rotated, 0, 40, 100);  // re-armed after ~30 s of learning
  assert(h.ac.ready_mask);
  c = h.promote();
  assert(!c.keep_old && std::fabs(double(c.credited_q16) / 65536.0) > 2);

  // First install with no calibration at all: learning from the start.
  Sim first;
  ulp_ac_begin_learning(&first.ac, 0);
  first.still(installed.at(0), 100);
  first.flow(installed, 0, 4, 60);
  assert(first.ac.ready_mask);
  c = first.promote();
  assert(!c.keep_old && c.cal.axis_a == 0 && c.cal.axis_b == 1);
  assert(std::fabs(c.cal.center[0] - 30) < 1 && std::fabs(c.cal.radius[0] - 20) < 1.5);
  first.flow(installed, 4, 6, 60);
  assert(std::fabs(std::fabs(first.turns()) - (std::fabs(double(c.credited_q16) / 65536.0) + 6)) < 0.1);

  // A weak or one-dimensional signal never becomes ready.
  Sim weak;
  ulp_ac_begin_learning(&weak.ac, 0);
  const Loop line{{30, -25, 20}, {10, 8, 0}, {0, 0, 0}};
  weak.flow(line, 0, 20, 50);
  assert(!weak.ac.ready_mask);
  const Loop faint{{30, -25, 20}, {0.6, 0, 0}, {0, 0.6, 0}};
  weak.flow(faint, 0, 20, 50);
  assert(!weak.ac.ready_mask);
  return 0;
}
