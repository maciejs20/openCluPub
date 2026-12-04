// Decisions of the run-time radio options (Z-1023, Z-1018); see radio_plan.h.

#include "radio_plan.h"

namespace power_radio
{

// See radio_plan.h.
RoamingPlan plan_roaming(bool wanted, bool accepted)
{
  RoamingPlan p;
  p.fast_transition = wanted && accepted;
  if (!wanted)
  {
    p.note = RoamingNote::Off;
  }
  else
  {
    p.note = accepted ? RoamingNote::On : RoamingNote::Refused;
  }
  return p;
}

// See radio_plan.h.
bool light_sleep_needs_switch(bool wanted, bool current)
{
  return wanted != current;
}

// See radio_plan.h.
bool light_sleep_refused(bool wanted, bool switched, bool switch_ok)
{
  return wanted && switched && !switch_ok;
}

} // namespace power_radio
