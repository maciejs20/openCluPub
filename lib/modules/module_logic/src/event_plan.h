#pragma once

// Purpose: raises the events a lib/modules/value_events change planned (AnalogIN, AnalogOUT, ONEW_SENSOR) through a
// FeatureHost, in the CLU order; part of module_logic.  Grenton task only.

#include "feature_host.h"
#include "value_events.h"

namespace module_logic
{

// Raises the events of `plan` on `slot` in order; a step with an argument goes as a number (EVENT_ARGS_FLOAT,
// lAnalogINClass_Isr dump 0xa2b40-0xa2b4c, l1WireClass_Isr dump:312872-313106), the others without an argument.
void raise_plan(FeatureHost &host, int slot, const grenton::value_events::Plan &plan);

} // namespace module_logic
