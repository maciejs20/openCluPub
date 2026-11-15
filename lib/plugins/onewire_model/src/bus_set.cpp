// Decisions of the 1-Wire plugin across several buses.  See bus_set.h.

#include "bus_set.h"

#include <cstring>

#include "bus_runtime.h"

namespace onewire_model
{
namespace
{

// Rank of a state: higher is worse; Off is not ranked.
int state_rank(BusState s)
{
  switch (s)
  {
  case BusState::Off: return -1;
  case BusState::Ok: return 0;
  case BusState::NoDevices: return 1;
  case BusState::BusError: return 2;
  case BusState::NoPin: return 3;
  case BusState::PinConflict: return 4;
  case BusState::DriverError: return 5;
  }
  return -1;
}

} // namespace


// Looks at the entries after `last`, wrapping around, `last` itself last.
uint8_t next_bus(uint8_t last, const bool *active, uint8_t n)
{
  if (active == nullptr || n == 0)
  {
    return kNoBus;
  }
  const uint8_t from = last < n ? static_cast<uint8_t>(last + 1) : 0;
  for (uint8_t k = 0; k < n; ++k)
  {
    const uint8_t i = static_cast<uint8_t>((from + k) % n);
    if (active[i])
    {
      return i;
    }
  }
  return kNoBus;
}

// By id: gone, changed or equal.
BusChange bus_change(const BusConfig &running, const Config &next)
{
  const int i = find_bus(next, running.id);
  if (i < 0)
  {
    return BusChange::Remove;
  }
  return bus_equal(running, next.buses[i]) ? BusChange::Keep : BusChange::Restart;
}

// Order: own table, claimed elsewhere, room on this bus, room on the board.
RomPlace place_rom(const RomOwner &owner, uint8_t bus, uint8_t bus_count, uint16_t total, uint16_t total_limit)
{
  if (owner.bus == bus)
  {
    return RomPlace::Known;
  }
  if (owner.bus != kNoBus && owner.claimed)
  {
    return RomPlace::Duplicate;
  }
  if (bus_count >= kSensorCap)
  {
    return RomPlace::Full;
  }
  if (owner.bus != kNoBus)
  {
    return RomPlace::Move;
  }
  return total < total_limit ? RomPlace::Add : RomPlace::Full;
}

// The highest rank wins.
BusState worst_state(const BusState *states, uint8_t n)
{
  BusState worst = BusState::Off;
  for (uint8_t i = 0; states != nullptr && i < n; ++i)
  {
    if (state_rank(states[i]) > state_rank(worst))
    {
      worst = states[i];
    }
  }
  return worst;
}

// Only the two problems have API names.
const char *rom_place_name(RomPlace p)
{
  switch (p)
  {
  case RomPlace::Duplicate: return "duplicate_rom";
  case RomPlace::Full: return "full";
  case RomPlace::Known:
  case RomPlace::Add:
  case RomPlace::Move: break;
  }
  return "";
}

} // namespace onewire_model
