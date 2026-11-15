// Threshold with hysteresis for analogue channels bound to a digital input (see threshold.h). Pure logic, tested
// natively.

#include "threshold.h"

namespace plugins
{

// Output goes on at `value` >= `high` and off at `value` < `low`, unchanged between them.  Returns true
// when the output changed.
bool threshold_update(ThresholdState &state, int32_t value, int32_t low, int32_t high)
{
  const bool prev = state.output;
  if (value >= high)
  {
    state.output = true;
  }
  else if (value < low)
  {
    state.output = false;
  }
  // W strefie [low, high) wyjście się nie zmienia (histereza).
  return state.output != prev;
}

} // namespace plugins
