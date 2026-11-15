#pragma once

// Threshold with hysteresis for analog channels bound to a digital input.
// A value above `high` -> output = 1; a value below `low` -> output = 0.
// In the hysteresis zone (low..high) the output does not change.
// Decision 2026-10-09 (clu-plugins.md 4.4).
//
// Callable from any thread (pure function).

#include <cstdint>

namespace plugins
{

struct ThresholdState
{
  bool output = false; // current output (0 or 1)
};

// Processes a new analog value. Returns true when the output changed.
// `low` < `high`: hysteresis zone = [low, high).
bool threshold_update(ThresholdState &state, int32_t value, int32_t low, int32_t high);

} // namespace plugins
