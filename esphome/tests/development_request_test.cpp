#include <cassert>
#include <cmath>
#include <cstdio>
#include "development_request.h"

int main() {
  // Nothing heard yet: neither a request nor off.
  assert(!development_wanted(NAN, 0) && !development_off(NAN));
  // Switch off.
  assert(!development_wanted(0.0f, 0) && development_off(0.0f));
  // A new request is wanted once; the same number after serving it is not
  // (e.g. after the 30-minute timeout), and the next number is.
  assert(development_wanted(1.0f, 0));
  assert(!development_wanted(1.0f, 1) && !development_off(1.0f));
  assert(development_wanted(2.0f, 1));
  // A base whose stored number restarted still differs from the served one.
  assert(development_wanted(1.0f, 7));
  std::puts("development_request_test passed");
}
