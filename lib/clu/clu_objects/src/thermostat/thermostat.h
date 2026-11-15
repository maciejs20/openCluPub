#pragma once

// Purpose: Thermostat virtual object (class 18, and MultiFanACThermostat class 46 with the same tables) of CLU
// 5.15.24: 26 features (0..25, with the FanCoil and FanController features 15..25 the class-18 XML does not list), 9
// methods, the events OnChange, OnStart, OnStop, OnOutOn, OnOutOff, OnHolidayModeOn, OnHolidayModeOff and the
// internal vectors 7, 8, 9; the hidden Scheduler (class 16) for Data / Min / Max; recalculation by events (Source
// vector 0, hidden Scheduler, mode change, Start, holiday set point) run from the event queue of the runtime; the 1
// s poll; the persisted NORMAL / HOLIDAY / flags record in a:\SETTINGS.USR (type TERMOSTAT, keyed by the pool index,
// first-update rule, object_settings/settings_usr.h). Grenton task only. Invariants: at most kPoolSize thermostats
// of classes 18 and 46 together per script (the 65th is nil); memory per object taken when it is created and freed
// on reload; the records are read again from a:\\SETTINGS.USR at every start.

#include <cstddef>
#include <cstdint>

namespace clu_objects::thermostat
{

// Thermostat pool of the CLU (FUN_000a5f1c, N:121898: `0x3f < i`), shared with MultiFanACThermostat (46).
inline constexpr std::size_t kPoolSize = 64;

// Grenton XML class ID for Thermostat.
inline constexpr int kClassId = 18;
// MultiFanACThermostat: the same CLU class with another class byte (FUN_000a4a84, N:121194).
inline constexpr int kMultiFanClassId = 46;

// Registers classes 18 and 46, the ticks, reset and event observer with the runtime catalogue.
bool register_plugin();

// Frees every thermostat on a new script load (the records stay).
void reset();

// True when a Data / Min / Max access found the Scheduler pool full, so a thermostat has no hidden Scheduler
// (A-36), since the last script load; shown on the dashboard.
bool scheduler_missing();

} // namespace clu_objects::thermostat
