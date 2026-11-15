#pragma once

// Decisions of the 1-Wire plugin across several buses (docs/clu-plugins.md 13.2): which bus the cluio task steps
// next, what a configuration change does to a running bus, and where a ROM found by a scan goes (the ROM is the
// identity of a sensor across buses: a binding "onewire/<rom>" names no bus, so a sensor may move between pins).
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <cstdint>

#include "bus_runtime.h"
#include "onewire_config.h"

namespace onewire_model
{

// "No bus" (no owner, nothing to step).
constexpr uint8_t kNoBus = 0xFF;

// Next bus after `last` (round robin) among the `n` entries of `active` that are true; kNoBus when none.  `last`
// kNoBus starts at entry 0.
uint8_t next_bus(uint8_t last, const bool *active, uint8_t n);

// What a configuration change does to a running bus.
enum class BusChange : uint8_t
{
  Keep = 0, // the same id, switch and pin: it keeps running with its sensors
  Restart,  // the same id with another pin or switch: stop it (its sensors disconnect), start it again
  Remove,   // the id is gone: stop it and free it
};

// Change for the running bus `running` given the new configuration `next` (matched by id).
BusChange bus_change(const BusConfig &running, const Config &next);

// Where the sensor table of a ROM is.
struct RomOwner
{
  uint8_t bus = kNoBus; // bus whose table holds the ROM, kNoBus when none
  bool claimed = false; // that bus found it in its last scan or reads it, and its last read did not fail
};

// What to do with a ROM bus `bus` found (or a bound ROM to place on `bus`).
enum class RomPlace : uint8_t
{
  Known = 0, // already in this bus' table
  Add,       // new: add it to this bus' table
  Move,      // in the table of another bus that no longer claims it: move its entry here
  Duplicate, // claimed by another bus: keep it there, warn "duplicate_rom"
  Full,      // no room: this bus' table holds kSensorCap entries, or all buses hold `total_limit`
};

// Decision for a ROM seen on `bus`.  `bus_count`: entries of this bus' table; `total`: entries of all tables;
// `total_limit`: the board's sensor limit.  A move keeps the total.
RomPlace place_rom(const RomOwner &owner, uint8_t bus, uint8_t bus_count, uint16_t total, uint16_t total_limit);

// Worst state of `n` enabled buses for the single deprecated "bus" field (driver_error, pin_conflict, no_pin,
// bus_error, no_devices, ok from worst to best; Off ignored); Off when none is enabled.
BusState worst_state(const BusState *states, uint8_t n);

// API text of a placement problem ("duplicate_rom", "full"; "" otherwise).
const char *rom_place_name(RomPlace p);

} // namespace onewire_model
