#pragma once

// Purpose: edge merging for digital inputs on the way to the port queue.  When an event
// cannot be inserted (queue full) it stays in the channel's merge state; later changes of the
// same input merge into it (last value, edge count) and the insert is retried on the next
// loop, so a short press is not lost (docs/clu-plugins.md 4.5).
//
// Pure logic; may be called from any thread, but one EdgeMergeState belongs to one channel
// and must be used from one thread only.

#include <cstdint>

namespace plugins
{

// Merge state of one input channel.
struct EdgeMergeState
{
  bool pending = false;  // an event is waiting for delivery
  bool value = false;    // last value seen
  uint8_t edges = 0;     // number of edges merged so far (saturates at 0xFF)
};

// Records a new value.  Starts a pending event (1 edge) when none is waiting, otherwise
// merges into it: the value is replaced and an edge is counted when it differs.
// Returns true when the value is a new edge.
bool edge_merge_update(EdgeMergeState &state, bool new_value);

// Takes the pending event and clears the state.  Returns false when nothing is pending.
bool edge_merge_take(EdgeMergeState &state, bool &value_out, uint8_t &edges_out);

// Offers one event to the queue.  `context` is passed through.  Returns true when the event
// was inserted.
using EdgePostFn = bool (*)(void *context, bool value, uint8_t edges);

// What edge_submit() did.
enum class EdgeSubmit : uint8_t
{
  Idle,     // nothing pending, nothing offered
  Posted,   // the event was inserted and the state is clear
  Retained  // the insert failed; the event stays pending and is offered again next time
};

// One step of the insert / merge / retry decision, called every loop for a channel.
// `changed` says whether the debounced value changed in this loop; if so `value` is merged
// into the pending event (or starts one).  Then a pending event, new or retained from an
// earlier loop, is offered through `post`.  A failed insert leaves the state untouched.
EdgeSubmit edge_submit(EdgeMergeState &state, bool changed, bool value, EdgePostFn post, void *context);

} // namespace plugins
