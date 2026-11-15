#pragma once

// PANELSENSTEMP (20) and PANELSENSLIGHT (21) Lua integration: the CLU lSensClass setters / getters / method 0 and
// the SmartPanel module sampling stage (objects_sensors.cpp).  Used by smartpanel::register_plugin() and the
// SmartPanel plugin tick / reset; set_sensor_value() is the host entry of the value ports (src/grenton/task.cpp).
//
// Thread safety: all functions must be called from the grenton task only.

#include "class_catalog.h"

struct lua_State;

namespace smartpanel
{

// Class IDs for the two sensor types.
constexpr int kClassSensTemp  = 20;
constexpr int kClassSensLight = 21;

// Wires construct, write_results, push_results and execute in `plugin` (the same for both classes: the CLU has one
// class lSensClass for both).
void configure_sensor_plugin(grenton::runtime::ClassPlugin &plugin);

// Sets the measured quantity (°C for PANELSENSTEMP, % for PANELSENSLIGHT) the module stage of the sensor at Vm slot
// `slot` samples from the next tick on.  Events come only from the module reports of tick_sensors().  A slot
// without a sensor object is ignored.
void set_sensor_value(lua_State *state, int slot, int class_id, double value);

// One 100 ms step of the module stage of every sensor object (called from the SmartPanel plugin tick).
void tick_sensors(lua_State *state);

// Frees every sensor object and the module calibration (called from the SmartPanel plugin reset on a new script).
void reset_sensor_state();
// Start value of the objects of class `class_id` (kClassSensTemp / kClassSensLight) created from now on: `value` when
// `has_value` (the last value of the bound source, held across a script reload), else the A-12 filler.  Not
// cleared by reset_sensor_state(); another class is ignored.
void seed_sensor_input(int class_id, bool has_value, double value);

} // namespace smartpanel
