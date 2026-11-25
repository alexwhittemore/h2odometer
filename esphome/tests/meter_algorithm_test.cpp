#include "../meter_algorithm.h"
#include <cassert>
#include <cmath>
int main(){
  MeterAlgorithm m; m.start_calibration();
  for(int i=0;i<100;i++){float a=i*6.283185307f/100; m.sample(50+20*cosf(a),-30+12*sinf(a),2);}
  assert(m.finish_calibration());
  for(int i=0;i<=200;i++){float a=i*6.283185307f/100;m.sample(50+20*cosf(a),-30+12*sinf(a),2);}
  assert(fabs(fabs(m.signed_cycles)-2.0)<0.03);
  MeterAlgorithm slow; slow.cal=m.cal;
  for(int i=0;i<=4000;i++){float a=i*6.283185307f/4000;slow.sample(50+20*cosf(a),-30+12*sinf(a),2);}
  assert(fabs(fabs(slow.signed_cycles)-1.0)<0.02);
  MeterAlgorithm reverse; reverse.cal=m.cal;
  for(int i=0;i<=200;i++){float a=-i*6.283185307f/100;reverse.sample(50+20*cosf(a),-30+12*sinf(a),2);}
  assert(fabs(reverse.signed_cycles + m.signed_cycles)<0.03);
  MeterAlgorithm stationary; stationary.cal=m.cal;
  for(int i=0;i<2000;i++) stationary.sample(70, -30 + ((i%2) ? .01f : -.01f), 2);
  assert(fabs(stationary.signed_cycles) < .01);
  MeterAlgorithm flat; flat.start_calibration();
  for(int i=0;i<100;i++){float x=20*cosf(i*6.283185307f/100);flat.sample(x,x*0.8f,0);}
  assert(!flat.finish_calibration());
  MeterAlgorithm weak; weak.start_calibration();
  for(int i=0;i<100;i++){float a=i*6.283185307f/100;weak.sample(.2f*cosf(a),.2f*sinf(a),0);}
  assert(!weak.finish_calibration());
}
