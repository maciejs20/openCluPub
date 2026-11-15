// AnalogIN field logic (lAnalogINClass of the CLU, dump:297964-298665): module reports, the computed
// features and the range setters.  See value_events.h.

#include "value_events.h"

namespace grenton::value_events
{
namespace
{

// Range events of the TF-Bus 2.0 branch of lAnalogINClass_Isr (dump 0xa2b7a-0xa2c46): limits are
// min/scale and max/scale; OnOutOfRange outside them, OnSwitchOn when crossing the lower limit
// upward, OnSwitchOff when crossing it downward, OnInRange when coming back from outside.
void add_range_events(const AnalogIn &f, Plan &plan)
{
  const double max = f.max / f.scale;
  const double min = f.min / f.scale;
  if (f.curr > max || f.curr < min)
  {
    plan.add(kAinOnOutOfRange);
  }
  if (f.curr > min && f.prev <= min)
  {
    plan.add(kAinOnSwitchOn);
  }
  if (f.curr <= min && f.prev > min)
  {
    plan.add(kAinOnSwitchOff);
  }
  if ((f.prev > max || f.prev < min) && f.curr >= min && f.curr <= max)
  {
    plan.add(kAinOnInRange);
  }
}

} // namespace

// Applies one module report (vector 2, value in 1/100 V).  `curr` changes even when the change stays
// within the sensitivity (dump 0xa2b00 stores it before the check); only then nothing is raised and
// `prev` stays, so small steps add up until they pass the sensitivity.
Plan analog_in_report(AnalogIn &fields, std::uint32_t hundredths)
{
  Plan plan;
  const double value = static_cast<double>(hundredths) / 100.0;
  if (fields.curr == value)
  {
    return plan;
  }
  fields.curr = value;
  const double diff = fields.curr - fields.prev;
  if (!(diff > fields.sensitivity) && !(-diff > fields.sensitivity))
  {
    return plan;
  }
  plan.add(kAinOnValueChange, true, analog_in_value(fields));
  // diff > 0 rises; any other difference (it is not 0 here) lowers (dump 0xa2b50-0xa2b6c).
  plan.add(diff > 0 ? kAinOnValueRise : kAinOnValueLower);
  add_range_events(fields, plan);
  fields.prev = fields.curr;
  return plan;
}

// curr * scale (lAnalogIN_myScaledValue).
double analog_in_value(const AnalogIn &fields)
{
  return fields.curr * fields.scale;
}

// curr * 100 / (max / scale), the TF-Bus 2.0 branch of lAnalogINClass_ValuePr.
double analog_in_percent(const AnalogIn &fields)
{
  const double max = fields.max / fields.scale;
  return fields.curr * 100 / max;
}

// New minimum only below the maximum (lAnalogINClass_MinValue, TF-Bus 2.0).
bool analog_in_set_min(AnalogIn &fields, double value)
{
  if (!(value < fields.max))
  {
    return false;
  }
  fields.min = value;
  return true;
}

// New maximum only above the minimum (lAnalogINClass_MaxValue, TF-Bus 2.0).
bool analog_in_set_max(AnalogIn &fields, double value)
{
  if (!(value > fields.min))
  {
    return false;
  }
  fields.max = value;
  return true;
}

} // namespace grenton::value_events
