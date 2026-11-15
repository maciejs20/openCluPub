// ONEW_SENSOR field logic (l1WireClass of the CLU, dump:312505-313106): readings, status
// reports, the Value getter and the threshold / range setters.

#include "value_events.h"

#include "convert.h"

#include <cstdlib>

namespace grenton::value_events
{
namespace
{

// Raises OnConnect and marks the sensor connected unless it already is (dump 0xa9282-0xa9294).
void connect(OneWire &fields, Plan &plan)
{
  if (fields.status != kOwConnected)
  {
    plan.add(kOwOnConnect);
    fields.status = kOwConnected;
  }
}

} // namespace

// 850 and 0x7fff are not temperatures (dump 0xa313e-0xa314c).
bool one_wire_valid(std::int16_t tenths)
{
  return tenths != 850 && tenths != 0x7fff;
}

// Reading report, vectors 1 and 2 (dump 0xa91d6-0xa9296).  A `prev` that is not a temperature
// takes the reading first (the start value -2550 is a temperature, so it stays and the first reading
// moves by more than the threshold).
Plan one_wire_reading(OneWire &fields, std::int16_t tenths)
{
  Plan plan;
  if (!one_wire_valid(tenths) || fields.value == tenths)
  {
    return plan;
  }
  if (!one_wire_valid(fields.prev))
  {
    fields.prev = tenths;
  }
  fields.value = tenths;
  if (fields.max < fields.value || fields.value < fields.min)
  {
    plan.add(kOwOnOutOfRange);
  }
  if (std::abs(static_cast<int>(tenths) - static_cast<int>(fields.prev)) >= fields.trigger)
  {
    plan.add(kOwOnValueChange, true, static_cast<double>(fields.value) / 10.0);
    if (fields.prev < fields.value)
    {
      plan.add(kOwOnValueRise);
    }
    else if (fields.value < fields.prev)
    {
      plan.add(kOwOnValueLower);
    }
    fields.prev = fields.value;
  }
  connect(fields, plan);
  return plan;
}

// Status report, vector 9 (dump 0xa92d8-0xa9316): the same status changes nothing; leaving CONNECTED
// raises OnDisconnect, otherwise a parameter equal to CONNECTED raises OnConnect; the low byte is stored.
Plan one_wire_status(OneWire &fields, std::uint16_t raw)
{
  Plan plan;
  const auto state = static_cast<std::int16_t>(raw & 0xffu);
  if (fields.status == state)
  {
    return plan;
  }
  if (fields.status == kOwConnected)
  {
    plan.add(kOwOnDisconnect);
  }
  else if (static_cast<std::int16_t>(raw) == kOwConnected)
  {
    plan.add(kOwOnConnect);
  }
  fields.status = state;
  return plan;
}

// value / 10 when it is a temperature (l1WireClass_Value, dump 0xa8f0a-0xa8f3e).
bool one_wire_value(const OneWire &fields, double &out)
{
  if (!one_wire_valid(fields.value))
  {
    return false;
  }
  out = static_cast<double>(fields.value) / 10.0;
  return true;
}

// Threshold * 10 (l1WireClass_Threshold).
void one_wire_set_threshold(OneWire &fields, double value)
{
  fields.trigger = detail::to_i16(value * 10);
}

// MinValue * 10 (l1WireClass_MinValue).
void one_wire_set_min(OneWire &fields, double value)
{
  fields.min = detail::to_i16(value * 10);
}

// MaxValue * 10 (l1WireClass_MaxValue).
void one_wire_set_max(OneWire &fields, double value)
{
  fields.max = detail::to_i16(value * 10);
}

} // namespace grenton::value_events
