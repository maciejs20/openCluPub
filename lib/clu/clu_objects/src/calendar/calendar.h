#pragma once

// Purpose: Grenton Calendar virtual object (class 15).
// Evaluates CRON rules, raises events (OnCalendar, OnStart, OnStop, OnCancel) and keeps the rule and the state in
// a:\SETTINGS.USR (type CAL, first-update rule; object_settings/settings_usr.h).
// Grenton task and native tests only.
// Invariants: one calendar per OBJECT:new(15), allocated when created and freed on reload; the pool index is the
// creation order among the calendars of the script.

#include <cstddef>

namespace clu_objects::calendar
{

// Registers the Calendar class plugin with the runtime class catalogue.
bool register_plugin();

// Clears all calendar slot state on new script load.
void reset();

} // namespace clu_objects::calendar
