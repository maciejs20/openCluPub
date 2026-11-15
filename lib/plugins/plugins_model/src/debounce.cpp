// Contact debounce of the digital inputs of the CLU plugins (see debounce.h). Pure logic, tested natively.

#include "debounce.h"

namespace plugins
{

// Feeds one raw sample at `now_ms` (inverted first when `invert`); the confirmed value changes only after
// the sample stayed the same for `stable_ms` (wrap-safe); with `stable_ms` 0 every sample is confirmed at once (a
// pass-through, so the panel adds no filter in front of the module filter).  Returns true when the confirmed
// value changed.
bool debounce_update(
    DebounceState &state,
    bool raw_value,
    uint32_t now_ms,
    uint32_t stable_ms,
    bool invert)
{
  // Invert before processing.
  const bool value = invert ? !raw_value : raw_value;

  if (stable_ms == 0)
  {
    // No debounce: the sample is the confirmed value (no second equal sample needed).
    state.candidate = value;
    state.since_ms = now_ms;
    const bool changed = value != state.confirmed;
    state.confirmed = value;
    return changed;
  }

  if (value != state.candidate)
  {
    // New candidate: restart the timer.
    state.candidate = value;
    state.since_ms = now_ms;
    return false;
  }

  // The candidate holds: check whether the confirmation time has passed.
  // Wrap-safe for millis().
  const uint32_t elapsed = now_ms - state.since_ms;
  if (elapsed >= stable_ms && value != state.confirmed)
  {
    state.confirmed = value;
    return true;
  }
  return false;
}

} // namespace plugins
