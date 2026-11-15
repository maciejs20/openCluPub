// Edge merging and the insert / merge / retry decision for digital inputs.
// Pure logic, see edge_merge.h.

#include "edge_merge.h"

namespace plugins
{

// Starts a pending event or merges into the one that is waiting.
bool edge_merge_update(EdgeMergeState &state, bool new_value)
{
  if (!state.pending)
  {
    state.pending = true;
    state.value = new_value;
    state.edges = 1;
    return true;
  }
  if (state.value != new_value)
  {
    state.value = new_value;
    if (state.edges < 0xFF)
    {
      ++state.edges;
    }
    return true;
  }
  return false;
}

// Hands out the pending event and clears the state.
bool edge_merge_take(EdgeMergeState &state, bool &value_out, uint8_t &edges_out)
{
  if (!state.pending)
  {
    return false;
  }
  value_out = state.value;
  edges_out = state.edges;
  state.pending = false;
  state.edges = 0;
  return true;
}

// Merges a new change, then offers the pending event.  The state is cleared only after the
// insert succeeded: that is what keeps a short press alive while the queue is full.
EdgeSubmit edge_submit(EdgeMergeState &state, bool changed, bool value, EdgePostFn post, void *context)
{
  if (changed)
  {
    edge_merge_update(state, value);
  }
  if (!state.pending)
  {
    return EdgeSubmit::Idle;
  }
  if (post != nullptr && post(context, state.value, state.edges))
  {
    state.pending = false;
    state.edges = 0;
    return EdgeSubmit::Posted;
  }
  return EdgeSubmit::Retained;
}

} // namespace plugins
