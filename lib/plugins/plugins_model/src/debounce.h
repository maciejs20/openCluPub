#pragma once

// Contact debounce of the digital inputs.
// The filter confirms a state change after `stable_ms` milliseconds of a stable signal.
// Inverted logic (invert): true = input active low.
//
// Callable from any thread (pure logic).

#include <cstdint>

namespace plugins
{

struct DebounceState
{
  bool confirmed = false;   // last confirmed value
  bool candidate = false;   // candidate (new value before confirmation)
  uint32_t since_ms = 0;    // time of the last candidate change
};

// Updates the debounce state; `stable_ms` 0 confirms every sample at once (pass-through).  Returns true when the
// confirmed value changed.
// `raw_value` - current pin value (before inversion).
// `now_ms` - current time [ms] (e.g. millis()).
// `stable_ms` - confirmation time [ms].
// `invert` - when true, the output is the negated input.
bool debounce_update(
    DebounceState &state,
    bool raw_value,
    uint32_t now_ms,
    uint32_t stable_ms,
    bool invert = false);

} // namespace plugins
