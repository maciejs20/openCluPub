// Implementation of the beWave to Satel value mapping (bewave_values.h).
#include "bewave_values.h"

#include <string_view>

namespace bewave_map
{
namespace
{

// 0/1 of a Bit; nullopt for Absent and Unknown.
std::optional<std::uint8_t> bit_value(Bit b)
{
  if (b == Bit::On)
  {
    return 1;
  }
  if (b == Bit::Off)
  {
    return 0;
  }
  return std::nullopt;
}

} // namespace

// violation first, else input_state text (alarm.md 2.3).
std::optional<std::uint8_t> input_value(const Record &r)
{
  if (r.violation != Bit::Absent)
  {
    return bit_value(r.violation);
  }
  if (!r.input_state)
  {
    return std::nullopt;
  }
  const std::string_view s = *r.input_state;
  if (s == "NORMAL")
  {
    return 0;
  }
  if (s == "VIOLATION")
  {
    return 1;
  }
  return std::nullopt;
}

// on_off as 0/1 (alarm.md 2.4).
std::optional<std::uint8_t> output_value(const Record &r)
{
  return bit_value(r.on_off);
}

// arming_status per D2 (alarm.md 2.2).
std::optional<std::uint8_t> zone_value(const Record &r)
{
  if (!r.arming_status)
  {
    return std::nullopt;
  }
  const std::string_view s = *r.arming_status;
  if (s == "ARMED" || s == "PARTIALLY_ARMED")
  {
    return 1;
  }
  if (s == "DISARMED")
  {
    return 0;
  }
  return std::nullopt;
}

// Latches on the first unknown, clears on a known value.
bool UnknownLatch::on_value(bool known)
{
  if (known)
  {
    latched_ = false;
    return false;
  }
  const bool first = !latched_;
  latched_ = true;
  return first;
}

// Known values replace Value; unknown keeps it and feeds the latch.
TrackedValue::Update TrackedValue::update(std::optional<std::uint8_t> v)
{
  Update u;
  u.count_unknown = latch.on_value(v.has_value());
  if (v && static_cast<std::int8_t>(*v) != value)
  {
    value = static_cast<std::int8_t>(*v);
    u.changed = true;
  }
  return u;
}

} // namespace bewave_map
