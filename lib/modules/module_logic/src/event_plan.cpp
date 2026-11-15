// Purpose: raising a value_events Plan through a FeatureHost (see event_plan.h); part of module_logic.

#include "event_plan.h"

namespace module_logic
{

// Each step as a number event when it has an argument, a plain event otherwise.
void raise_plan(FeatureHost &host, int slot, const grenton::value_events::Plan &plan)
{
  for (std::uint8_t i = 0; i < plan.count; ++i)
  {
    const grenton::value_events::Step &step = plan.steps[i];
    if (step.has_arg)
    {
      host.raise_number(slot, step.event, step.arg);
    }
    else
    {
      host.raise(slot, step.event);
    }
  }
}

} // namespace module_logic
