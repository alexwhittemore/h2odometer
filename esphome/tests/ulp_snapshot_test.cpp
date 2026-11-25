#include "../ulp_counter_snapshot.h"
#include <cassert>
int main() {
  volatile UlpCounterState state{};
  UlpCounterSnapshot out{};
  state.sequence = 2; state.successes = 7; state.raw[2] = 131072;
  state.tracker.turns_q16 = -123456789012LL; state.forward_high_q16 = 9999999999LL;
  assert(read_ulp_counter(state, out));
  assert(out.successes == 7 && out.raw[2] == 131072);
  assert(out.turns_q16 == -123456789012LL && out.forward_high_q16 == 9999999999LL);
  state.sequence = 3;
  assert(!read_ulp_counter(state, out));
}
