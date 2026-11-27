#pragma once

// Purpose: public API of the CLU_GATE_ALARM object classes (docs/gate-alarm/alarm.md 1.5, 2): Satel (103, at most one
// object), SatelZone (100), SatelInput (101), SatelOutput (102) fed through the alarm port (alarm_port.h), the four
// Jablotron stubs (150-153, D4: stored features, State/Value -1, no event), and the GATE ALARM registration list the
// firmware passes to clu_registry::register_all(Identity::GateAlarm, …) with the GATE ALARM CLU object and the GATE
// Timer of gate_objects.h.
// Threads: register_* and set_alarm_port() from the grenton task (or a native test) before the script load; the
// plugins, jablotron_in_use() and jablotron_objects() on the grenton task only.

#include <cstddef>

#include "alarm_port.h"
#include "gate_objects.h"

struct lua_State;

namespace gate_alarm_objects
{

// Registers Satel (class 103) with its tick and reset; false when the catalogue refused it.
bool register_satel();
// Registers SatelZone (100), SatelInput (101) and SatelOutput (102), each with its tick; false when refused.
bool register_satel_zone();
bool register_satel_input();
bool register_satel_output();
// Registers the Jablotron stubs: Jablotron (150, at most one object), JablotronSection (151), JablotronOutput (152)
// and JablotronDevice (153); false when the catalogue refused it.
bool register_jablotron();
bool register_jablotron_section();
bool register_jablotron_output();
bool register_jablotron_device();

// Registration list of the GATE ALARM identity, in registration order.
inline constexpr bool (*kAlarmRegistrations[])() = {&gate_objects::register_alarm_clu,
                                                    &gate_objects::register_timer,
                                                    &register_satel,
                                                    &register_satel_zone,
                                                    &register_satel_input,
                                                    &register_satel_output,
                                                    &register_jablotron,
                                                    &register_jablotron_section,
                                                    &register_jablotron_output,
                                                    &register_jablotron_device};
inline constexpr std::size_t kAlarmRegistrationCount = sizeof kAlarmRegistrations / sizeof kAlarmRegistrations[0];

// True while the running script has at least one Jablotron object (any of classes 150-153); the page shows them as
// "not supported" (docs/gate-alarm/alarm.md 2.6).
bool jablotron_in_use();

// Names (om.lua symbols) of the Jablotron objects of the running script in creation order, class by class; at most
// `cap` written to `names` (valid until the next script load); returns how many were written.
std::size_t jablotron_objects(lua_State *state, const char **names, std::size_t cap);

} // namespace gate_alarm_objects
