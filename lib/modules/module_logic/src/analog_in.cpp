// Purpose: the AnalogIN / PowerSupplyVoltage feature map and module report (see analog_in.h), part of module_logic.
// The field rules are lib/modules/value_events (lAnalogINClass, dump:297964-298665).  Grenton task only.

#include "analog_in.h"

#include "event_plan.h"

namespace module_logic::analog_in
{

namespace ve = grenton::value_events;

// Value, Value% and RawValue are read-only on TF-Bus 2.0; Scale, Sensitivity, MinValue and MaxValue are fields.
Access feature_access(int feature)
{
  switch (feature)
  {
  case kValue:
  case kValuePercent:
  case kRawValue:
    return Access::ReadOnly;
  case kScale:
  case kSensitivity:
  case kMinValue:
  case kMaxValue:
    return Access::Writable;
  default:
    return Access::None;
  }
}

// Scale and Sensitivity are taken as given; MinValue / MaxValue go through the value_events range rules.
void set_feature(ve::AnalogIn &fields, int feature, double value)
{
  switch (feature)
  {
  case kScale:
    fields.scale = value;
    break;
  case kSensitivity:
    fields.sensitivity = value;
    break;
  case kMinValue:
    ve::analog_in_set_min(fields, value);
    break;
  case kMaxValue:
    ve::analog_in_set_max(fields, value);
    break;
  default:
    break;
  }
}

// The computed Value (curr * scale) and Value%, the stored fields otherwise.
bool get_feature(const ve::AnalogIn &fields, int feature, double &value)
{
  switch (feature)
  {
  case kValue: value = ve::analog_in_value(fields); return true;
  case kValuePercent: value = ve::analog_in_percent(fields); return true;
  case kScale: value = fields.scale; return true;
  case kSensitivity: value = fields.sensitivity; return true;
  case kRawValue: value = fields.curr; return true;
  case kMinValue: value = fields.min; return true;
  case kMaxValue: value = fields.max; return true;
  default: return false;
  }
}

// lAnalogINClass_Methods (dump:30987-30992); SetInertia sets a field only TF-Bus 1.0 modules read.
int method_feature(int method)
{
  static constexpr int kMethodFeature[] = {kScale, kSensitivity, -1, kMinValue, kMaxValue};
  if (method < 0 || method >= static_cast<int>(sizeof kMethodFeature / sizeof kMethodFeature[0]))
  {
    return -1;
  }
  return kMethodFeature[method];
}

// The value_events plan of the report, raised in the CLU order.
void report(FeatureHost &host, int slot, ve::AnalogIn &fields, std::uint32_t hundredths)
{
  raise_plan(host, slot, ve::analog_in_report(fields, hundredths));
}

} // namespace module_logic::analog_in
