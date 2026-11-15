// Decisions of the tfbus task loop (tfbus_watch.h).
#include "tfbus_watch.h"

#include "tfbus_codes.h"

namespace tfbus::status
{

// Compares the two addresses against "none" (0xFF).
AddressEvent address_event(uint8_t before, uint8_t after) noexcept
{
  if (before == after)
  {
    return AddressEvent::None;
  }
  if (after == link::kUnassigned)
  {
    return AddressEvent::Lost;
  }
  return before == link::kUnassigned ? AddressEvent::Addressed : AddressEvent::Changed;
}

// The smaller of the two.
uint32_t wait_ms(uint32_t next_poll_ms, uint32_t max_ms) noexcept
{
  return next_poll_ms < max_ms ? next_poll_ms : max_ms;
}

// Counts zero waits; the limit-th becomes one tick.
uint32_t limit_zero_waits(uint32_t wait, uint8_t &zero_run, uint8_t limit) noexcept
{
  if (wait != 0)
  {
    zero_run = 0;
    return wait;
  }
  ++zero_run;
  if (zero_run < limit)
  {
    return 0;
  }
  zero_run = 0;
  return 1;
}

}  // namespace tfbus::status
