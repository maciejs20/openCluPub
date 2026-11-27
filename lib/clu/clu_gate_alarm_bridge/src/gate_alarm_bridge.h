// GATE ALARM alarm port over the beWave mapper (docs/gate-alarm/alarm.md 2, 4.1, 5): the Satel objects read State,
// LastError, the change counters and the values of one bewave_map::Mapper, and their commands go to Mapper::command
// with the effective code of the object. Grenton task only (the task that owns the mapper and runs Lua).
#pragma once

#include "alarm_port.h"
#include "bewave_mapper.h"

namespace gate_alarm_bridge
{

// Installs the AlarmPort of gate_alarm_objects reading `m`; nullptr removes the port (objects read "no connection").
// `m` stays owned by the caller and must outlive the installation.
void install(bewave_map::Mapper *m);

// Port answer of a mapper command result: Accepted and Ignored (scene SwitchOff, no error) are Queued, every other
// result is Refused.
gate_alarm_objects::CommandResult port_result(bewave_map::CommandResult r);

// Mapper action of a port action (same four actions).
bewave_map::Action mapper_action(gate_alarm_objects::Action a);

} // namespace gate_alarm_bridge
