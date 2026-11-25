#pragma once
#include <cmath>

// Arithmetic used by the experimental ESPHome firmware; not connected to the ULP.
// Cubic feet and rotations are double precision here to minimize accumulated error.
struct WaterCalibration {
  double cubic_feet_per_cycle = 0.0;
  double water_cubic_feet = 0.0;
  double high_water_cycle = 0.0;
  int direction = 0;
  bool valid = false;
  bool capturing = false;
  double start_reading = 0.0;
  double start_cycle = 0.0;

  void observe(double cycle) {
    if (!valid || !std::isfinite(cycle)) return;
    const double forward = cycle * direction;
    if (forward > high_water_cycle) {
      water_cubic_feet += (forward - high_water_cycle) * cubic_feet_per_cycle;
      high_water_cycle = forward;
    }
  }
  bool begin(double reading, double cycle) {
    if (!std::isfinite(reading) || !std::isfinite(cycle) || reading < 0) return false;
    start_reading = reading; start_cycle = cycle; capturing = true;
    return true;
  }
  bool finish(double reading, double cycle) {
    if (!capturing || !std::isfinite(reading) || !std::isfinite(cycle)) return false;
    const double volume = reading - start_reading;
    const double delta = cycle - start_cycle;
    // Reject zero/negative volume and insufficient movement. Keep the prior
    // calibration and total unchanged on failure, and allow the user to retry.
    if (volume <= 0 || std::fabs(delta) < 1.0) return false;
    const double scale = volume / std::fabs(delta);
    if (!std::isfinite(scale) || scale <= 0) return false;
    direction = delta > 0 ? 1 : -1;
    cubic_feet_per_cycle = scale;
    water_cubic_feet = reading; // explicit alignment to the mechanical reading
    high_water_cycle = cycle * direction;
    valid = true; capturing = false;
    return true;
  }
};
static WaterCalibration water;
