#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

// This algorithm is experimental until validated against the real meter.
// The total is an unwrapped signed cycle count; only positive motion adds water.
struct MeterCalibration {
  float center[3];
  float radius[3];
  uint8_t axis_a;
  uint8_t axis_b;
  bool valid;
};

class MeterAlgorithm {
 public:
  static constexpr unsigned MAX_SAMPLES = 6000;
  MeterCalibration cal{};
  double signed_cycles = 0;
  double forward_cycles = 0;
  bool collecting = false;
  bool phase_valid = false;
  float phase = 0;
  unsigned samples = 0;
  unsigned rejected = 0;
  float trace[MAX_SAMPLES][3];

  void start_calibration() { collecting = true; samples = 0; rejected = 0; }
  void cancel_calibration() { collecting = false; }
  bool finish_calibration() {
    collecting = false;
    if (samples < 24) return false;
    float low[3], high[3];
    for (int i=0; i<3; ++i) low[i]=high[i]=trace[0][i];
    for (unsigned j=1; j<samples; ++j) for (int i=0; i<3; ++i) {
      low[i]=fminf(low[i],trace[j][i]); high[i]=fmaxf(high[i],trace[j][i]);
    }
    int a=0,b=1;
    for (int i=0;i<3;i++) if (high[i]-low[i] > high[a]-low[a]) a=i;
    b=(a+1)%3;
    for(int i=0;i<3;i++) if (i!=a && high[i]-low[i]>high[b]-low[b]) b=i;
    float ra=(high[a]-low[a])*0.5f, rb=(high[b]-low[b])*0.5f;
    if (ra < 1.0f || rb < 1.0f) return false; // at least 2 microtesla peak-to-peak
    float ca=(high[a]+low[a])*0.5f, cb=(high[b]+low[b])*0.5f;
    double sumaa=0,sumbb=0,sumab=0; uint16_t bins=0;
    for(unsigned j=0;j<samples;j++) {
      float x=(trace[j][a]-ca)/ra, y=(trace[j][b]-cb)/rb;
      sumaa+=x*x; sumbb+=y*y; sumab+=x*y;
      float ang=atan2f(y,x); int bin=(int)((ang+3.14159265f)*(12.0f/6.28318531f));
      if (bin < 0) bin = 0;
      if (bin > 11) bin = 11;
      bins |= 1u << bin;
    }
    unsigned covered=0; for(int i=0;i<12;i++) if (bins&(1u<<i)) covered++;
    // Closely correlated axes do not define a usable two-dimensional loop.
    if (covered < 10 || sumaa <= 0 || sumbb <= 0 || (sumab*sumab)/(sumaa*sumbb) > 0.90) return false;
    MeterCalibration next{}; for(int i=0;i<3;i++){next.center[i]=(high[i]+low[i])*0.5f;next.radius[i]=(high[i]-low[i])*0.5f;}
    next.axis_a=a; next.axis_b=b; next.valid=true; cal=next; phase_valid=false;
    return true;
  }
  bool sample(float x, float y, float z) {
    float f[3]={x,y,z};
    if (!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)) { phase_valid=false; return false; }
    if (collecting && samples < MAX_SAMPLES) { std::memcpy(trace[samples++],f,sizeof(f)); }
    if (!cal.valid) return false;
    const int a=cal.axis_a, b=cal.axis_b;
    float ax=(f[a]-cal.center[a])/cal.radius[a], by=(f[b]-cal.center[b])/cal.radius[b];
    float mag=sqrtf(ax*ax+by*by);
    if (!std::isfinite(mag)||mag<0.20f||mag>2.5f) {phase_valid=false; rejected++; return false;}
    float next=atan2f(by,ax);
    if (!phase_valid) {phase=next;phase_valid=true;return true;}
    float delta=next-phase;
    if(delta>3.14159265f) delta-=6.28318531f;
    if(delta<-3.14159265f) delta+=6.28318531f;
    if(fabsf(delta)>1.57079633f) {phase_valid=false; rejected++;return false;}
    // Keep the last accepted phase so slow movement can cross the deadband.
    if(fabsf(delta)<0.015f) return true;
    phase=next;
    signed_cycles += delta/6.283185307179586;
    // Forward volume accounting is deliberately not enabled until physical direction is calibrated.
    return true;
  }
};

static MeterAlgorithm meter;
