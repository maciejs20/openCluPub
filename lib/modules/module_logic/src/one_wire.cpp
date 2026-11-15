// Purpose: the ONEW_SENSOR feature map, the hub report path and the hub sensor limit (see one_wire.h), part of
// module_logic.  The field rules are lib/modules/value_events (l1WireClass, dump:312505-313106).  Grenton task only.

#include "one_wire.h"

#include "event_plan.h"

namespace module_logic::one_wire
{

namespace ve = grenton::value_events;

namespace
{

// A number read.
Value number(double v)
{
  Value out;
  out.type = ValueType::Number;
  out.number = v;
  return out;
}

// An integer read.
Value integer(std::int64_t v)
{
  Value out;
  out.type = ValueType::Integer;
  out.integer = v;
  return out;
}

// Raises the hub records of `rep` on the sensor: the value record first (a reading, vectors 1/2), then the state
// record (vector 9).
void apply_hub_records(FeatureHost &host, int slot, ve::OneWire &fields, const ve::HubReport &rep)
{
  if (rep.value_record)
  {
    raise_plan(host, slot, ve::one_wire_reading(fields, rep.tenths));
  }
  if (rep.state_record)
  {
    raise_plan(host, slot, ve::one_wire_status(fields, rep.state));
  }
}

} // namespace

// Threshold, MinValue and MaxValue are fields; Value, Status and the serial numbers are read-only.
Access feature_access(int feature)
{
  switch (feature)
  {
  case kValue:
  case kStatus:
  case kHubSerialNumber:
  case kSensorSerialNumber:
    return Access::ReadOnly;
  case kThreshold:
  case kMinValue:
  case kMaxValue:
    return Access::Writable;
  default:
    return Access::None;
  }
}

// Value is nil when it is not a temperature; the range in degrees; Status and the serial numbers as integers.
Value get_feature(const ve::OneWire &fields, int feature)
{
  double v = 0;
  switch (feature)
  {
  case kValue: return ve::one_wire_value(fields, v) ? number(v) : Value{ValueType::Nil, 0, 0};
  case kThreshold: return number(fields.trigger / 10.0);
  case kMinValue: return number(fields.min / 10.0);
  case kMaxValue: return number(fields.max / 10.0);
  case kStatus: return integer(fields.status);
  case kHubSerialNumber: return integer(fields.hub_sn);
  // The CLU builds the 64-bit SensorSerialNumber in a 32-bit register and sign-extends it (asm 0xc4f2e-0xc4f4c,
  // F-82): a serial with bit 31 set reads negative.
  case kSensorSerialNumber: return integer(static_cast<std::int32_t>(fields.sensor_sn));
  default: return Value{};
  }
}

// The value_events setters (degrees * 10).
void set_feature(ve::OneWire &fields, int feature, double degrees)
{
  switch (feature)
  {
  case kThreshold: ve::one_wire_set_threshold(fields, degrees); break;
  case kMinValue: ve::one_wire_set_min(fields, degrees); break;
  case kMaxValue: ve::one_wire_set_max(fields, degrees); break;
  default: break;
  }
}

// Identity first, then the hub records of the loss and of the reading.
void apply_report(FeatureHost &host, int slot, ve::OneWire &fields, ve::HubSensor &hub, const Report &report)
{
  if (report.has_ident)
  {
    fields.hub_sn = report.hub_sn;
    fields.sensor_sn = report.sensor_sn;
  }
  if (report.lost)
  {
    apply_hub_records(host, slot, fields, ve::hub_lost(hub, report.hub_kind));
  }
  if (report.has_value)
  {
    apply_hub_records(host, slot, fields, ve::hub_reading(hub, report.hub_kind, report.hundredths));
  }
}

// Strictly below the limit: the limit itself is the last sensor the hub carries.
bool hub_accepts(std::uint8_t sensors_on_hub, std::uint8_t limit)
{
  return sensors_on_hub < limit;
}

} // namespace module_logic::one_wire
