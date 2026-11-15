// Event queue of the Vm, like the Lua command queue of the CLU (lua_cmd_system_event, US:13453 push_event_args):
// every event raised on an object and every internal event of a plugin is queued, and the queue runs in FIFO
// order right after the current Lua call (end of a req:, of a resumed coroutine, of a timer step, of a start).
// Running an object event calls the internal observers (l_base_class_add_internal_event) and then starts each Lua
// handler in its own coroutine (F-47); events raised meanwhile are appended and run in the same pass.  The ring
// (EventRing of clu_engine_core) lives in the Lua allocator (PSRAM and the Lua budget on the board) and grows on
// demand.  Grenton task only.

#include "req_eval.h"

#include "vm_internal.h"

#include <cstdint>
#include <cstring>

namespace grenton::runtime
{
// Frees the ring (before the state that owns its allocator is closed); the waiting entries are dropped.
void Vm::release_events()
{
  events_.release();
  events_running_ = false;
}

// Appends an object event of `slot` to the queue; dropped and counted without memory or outside the slots.
void Vm::call_event(lua_State *, int slot, int event, const EventArgs &args)
{
  if (!slot_in_range(slot) || event < 0 || event > 0xFF)
  {
    return;
  }
  QueuedEvent entry{};
  entry.slot = static_cast<std::int16_t>(slot);
  entry.event = static_cast<std::uint8_t>(event);
  entry.args = args;
  if (!events_.push(entry))
  {
    dropped_events_ += 1;
  }
}

// Appends a call of an internal handler to the queue; dropped and counted without memory.
void Vm::queue_internal(InternalHandler handler, void *ctx, const EventArgs &args)
{
  if (handler == nullptr)
  {
    return;
  }
  QueuedEvent entry{};
  entry.handler = handler;
  entry.ctx = ctx;
  entry.args = args;
  if (!events_.push(entry))
  {
    dropped_events_ += 1;
  }
}

// Runs one entry: an internal handler, or the observers and then every Lua handler of the object event (each in
// its own coroutine; no free coroutine drops it, F-47).  A slot dropped by a reload in between is skipped.
void Vm::dispatch_event(QueuedEvent &entry)
{
  // The internal handler and the observers run as protected host steps (a Lua error skips them, counted); the Lua
  // handlers are already protected by their coroutines.
  void *const step = &entry;
  if (entry.handler != nullptr)
  {
    host_step(&Vm::internal_event_step, step);
    return;
  }
  const int slot = entry.slot;
  if (!slot_in_range(slot))
  {
    return;
  }
  // Internal subscribers (l_base_class_add_internal_event) see every event, also one without Lua handlers.
  host_step(&Vm::observers_step, step);
  const EventList *events = stubs_[slot].events;
  if (events == nullptr || entry.event >= clu_env::kEventVectors)
  {
    return;
  }
  const int vector = entry.event;
  for (int n = 0; n < events->n[vector]; ++n)
  {
    spawn_fn(events->refs[vector][n], slot, entry.args);
  }
}

// Runs the queue, entries added meanwhile included, until it is empty or the pass bound (set_event_pass) is reached;
// a stop with events left is counted and the rest runs in the next call.  Nothing while it is already running (an
// event raised from a handler is appended and runs in this pass) or without a state.
void Vm::run_events()
{
  if (events_running_ || state_ == nullptr)
  {
    return;
  }
  events_running_ = true;
  const std::uint32_t start = clock_ms_ != nullptr ? clock_ms_() : 0;
  std::uint16_t ran = 0;
  QueuedEvent entry{};
  while (state_ != nullptr && events_.size() > 0)
  {
    const bool count_hit = events_per_pass_ != 0 && ran >= events_per_pass_;
    const bool time_hit = event_pass_ms_ != 0 && clock_ms_ != nullptr && clock_ms_() - start >= event_pass_ms_;
    if (count_hit || time_hit)
    {
      event_pass_limits_ = event_pass_limits_ == UINT16_MAX ? event_pass_limits_
                                                            : static_cast<std::uint16_t>(event_pass_limits_ + 1);
      break;
    }
    events_.pop(entry);
    dispatch_event(entry);
    ran = static_cast<std::uint16_t>(ran + 1);
  }
  events_running_ = false;
}

// Sets the bound of one run_events() call (0 = none of that kind).
void Vm::set_event_pass(std::uint16_t events, std::uint32_t pass_ms)
{
  events_per_pass_ = events;
  event_pass_ms_ = pass_ms;
}

// Queues an internal handler call on the Vm of `state`; nothing without a Vm.
void queue_internal_event(lua_State *state, InternalHandler handler, void *ctx, const EventArgs &args)
{
  if (Vm *vm = vm_of(state))
  {
    vm->queue_internal(handler, ctx, args);
  }
}

// Raises event `event` of `slot` without an argument (queued).
void raise_event(lua_State *state, int slot, int event)
{
  if (Vm *vm = vm_of(state))
  {
    vm->call_event(state, slot, event, EventArgs::none());
  }
}

// Raises event `event` of `slot` with one integer argument (queued).
void raise_event_with_int(lua_State *state, int slot, int event, std::int64_t value)
{
  if (Vm *vm = vm_of(state))
  {
    vm->call_event(state, slot, event, EventArgs::with_int(value));
  }
}

// Raises event `event` of `slot` with one number argument (queued).
void raise_event_with_number(lua_State *state, int slot, int event, double value)
{
  if (Vm *vm = vm_of(state))
  {
    vm->call_event(state, slot, event, EventArgs::with_number(value));
  }
}

} // namespace grenton::runtime
