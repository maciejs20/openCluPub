#pragma once

// Decisions of the tfbus task loop (src/tfbus/task.cpp) that need no hardware: the change of the own address between
// two looks at the link (what to log and count) and the event wait until the next link deadline.
//
// Pure functions: any thread.

#include <cstdint>

namespace tfbus::status
{

// What happened to the own address between two looks (0xFF = none).
enum class AddressEvent : uint8_t
{
  None,       // unchanged
  Addressed,  // none -> an address
  Changed,    // one address -> another
  Lost        // an address -> none (IO8 address loss, RESET)
};

// The event of the change from `before` to `after`.
AddressEvent address_event(uint8_t before, uint8_t after) noexcept;

// The event wait in ms: the time until the next link deadline (Link::ms_to_next_poll), at most `max_ms`.
uint32_t wait_ms(uint32_t next_poll_ms, uint32_t max_ms) noexcept;

// Bound on event waits of 0 ms in a row: `wait` passes unchanged and resets `zero_run` when not 0; the `limit`-th
// zero wait in a row becomes 1 ms (one tick) and starts a new run, so the task always yields in the end.
uint32_t limit_zero_waits(uint32_t wait, uint8_t &zero_run, uint8_t limit) noexcept;

}  // namespace tfbus::status
