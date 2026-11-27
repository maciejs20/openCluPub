// Satel values from beWave fields (docs/gate-alarm/alarm.md 2.2-2.4, D2): input (violation first, else input_state),
// output (on_off) and zone (arming_status). An unknown value keeps the previous Value and is counted once per object
// until a known value returns. Pure functions and small value types, no module state; any task.
#pragma once

#include "bewave_parse.h"

#include <cstdint>
#include <optional>

namespace bewave_map
{

// SatelInput Value 0/1 of a device record; nullopt = unknown (also when the record has no input field).
std::optional<std::uint8_t> input_value(const Record &r);

// SatelOutput Value 0/1 from `on_off`; nullopt = unknown or absent.
std::optional<std::uint8_t> output_value(const Record &r);

// SatelZone Value from `arming_status`: ARMED 1, PARTIALLY_ARMED 1, DISARMED 0; other text or absent → nullopt.
std::optional<std::uint8_t> zone_value(const Record &r);

// Counts an unknown value once until a known value clears it.
class UnknownLatch
{
public:
  // Feeds one value: returns true only for the first unknown after a known value (or after construction).
  bool on_value(bool known);
  // True while the last value fed was unknown.
  bool latched() const { return latched_; }

private:
  bool latched_ = false;
};

// One Value of an object: -1 until the first known value; unknown keeps the previous value.
struct TrackedValue
{
  // Result of one update.
  struct Update
  {
    bool changed = false;       // Value changed
    bool count_unknown = false; // this unknown is to be counted (first one, latch)
  };

  std::int8_t value = -1;
  UnknownLatch latch;

  // Applies `v`; returns what changed.
  Update update(std::optional<std::uint8_t> v);
};

} // namespace bewave_map
