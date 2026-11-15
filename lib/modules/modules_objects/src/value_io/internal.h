#pragma once

// Shared state of the value_io plugin files (not an API): the per-slot fields of the value objects
// and the class plugins defined in analog_in.cpp, analog_out.cpp and one_wire.cpp.  grenton task only.

#include "hub_report.h"
#include "value_events.h"

#include <cstdint>

struct lua_State;

namespace grenton::runtime
{
struct ClassPlugin;
}

namespace modules_objects::value_io::detail
{

// Which value object a Vm slot holds; None = another class (or a slot of an old script).
enum class Kind : std::uint8_t
{
  None = 0,
  AnalogIn,
  AnalogOut,
  OneWire,
};

// Fields of one value object.  Only the member of `kind` is meaningful.
struct SlotState
{
  Kind kind = Kind::None;
  // AnalogIN that is the PowerSupplyVoltage of IO_MODULE_DIN_8 or DIGITAL_INPUT_MINI_FM (fixed 24.0 V, A-4).
  bool supply = false;
  grenton::value_events::AnalogIn ain;
  grenton::value_events::AnalogOut aout;
  grenton::value_events::OneWire ow;
  // Report state of the sensor in its hub module (ONEW_SENSOR only).
  grenton::value_events::HubSensor hub;
};

// State of `slot`, or nullptr when the slot is out of range or the array was not allocated.
SlotState *slot_state(int slot);
// Number of value objects of the current script load (slot states in the table).
std::size_t slot_count();
// State at table position `i` (0..slot_count()-1) and its slot in `slot`; nullptr (slot -1) out of range.  The table
// keeps OBJECT:new order and slots are handed out in ascending order per load (script_load), so walking the positions
// visits the objects in ascending slot order, like the former 0..kVmSlotCap scan, at the cost of the objects only.
SlotState *slot_entry(std::size_t i, int &slot);
// State of the object of `self` (argument 1) when it is of `kind`; nullptr otherwise.
SlotState *self_state(lua_State *state, Kind kind, int &slot);
// Stores the module SN (argument 3, a module object) and the number (argument 4) in the slot and
// starts its fields with the CLU start values of `kind`.
void construct_value(lua_State *state, int slot, Kind kind);
// Raises the events of `plan` on `slot` (OnValueChange with its number argument).
void raise_plan(lua_State *state, int slot, const grenton::value_events::Plan &plan);

// The class plugins of the value objects (constant, defined in their files).
const grenton::runtime::ClassPlugin &analog_in_plugin();
const grenton::runtime::ClassPlugin &analog_out_plugin();
const grenton::runtime::ClassPlugin &one_wire_plugin();
const grenton::runtime::ClassPlugin &io8_voltage_plugin();
const grenton::runtime::ClassPlugin &mini_voltage_plugin();
// Tick hook of AnalogOUT (analog_out.cpp): the CLU on_timer step of every object.
void tick_analog_out(lua_State *state);

// Calls the AnalogOUT value callback injected from src/ (value_io.h set_analog_out_cb), if any.
void notify_analog_out(std::uint32_t sn, std::uint8_t number, double volts);

} // namespace modules_objects::value_io::detail
