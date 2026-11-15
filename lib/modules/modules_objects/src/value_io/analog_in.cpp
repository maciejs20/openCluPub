// AnalogIN objects (class 12, lAnalogINClass of the CLU): the AnalogIN of ANALOG_DIN and the PowerSupplyVoltage
// of IO_MODULE_DIN_8 and DIGITAL_INPUT_MINI_FM (the same CLU class, dump:269960-269963; the module sends the
// voltage in its STATUS like an analog input, `02 02 10 lo hi` → TFBus_2_0_ActionAin N:151765).  Features read
// from the slot fields, setters, the CLU method table and the module report are lib/modules/module_logic analog_in
// (shared with the static engine, field rules in lib/modules/value_events); this file is the Lua adapter: argument
// checks, the class tables, the module report entry point and the fixed supply report (A-4).  Each table is the OM
// XML table plus the hidden lAnalogINClass_Properties indexes it lacks (dump 0x1f950: 2 Scale, 4 RawValue,
// 7 StatisticState, 8 Load; 7 and 8 are stored cells, A-6).
// grenton task only.

// <climits> before lua.hpp: luaconf.h needs LLONG_MAX to pick the 64-bit lua_Integer.
#include <climits>

#include "lua.hpp"

#include "value_io/value_io.h"

#include "value_io/internal.h"

#include "analog_in.h"
#include "feature_tables.h"
#include "lua_host/lua_feature_host.h"

#include "class_catalog.h"
#include "xml_tables.h"

namespace modules_objects::value_io
{
namespace detail
{
namespace
{

namespace ain = module_logic::analog_in;

// The AnalogIN tables (XML plus the hidden lAnalogINClass_Properties indexes) are module_logic feature_tables.h.
using module_logic::tables::kAinFeatures;
using module_logic::tables::kIo8VoltageFeatures;
using module_logic::tables::kMiniVoltageFeatures;

// Applies the setter of feature `index` with the number at stack position `arg` (module_logic analog_in): a
// read-only feature (Value, Value%, RawValue) takes no argument and keeps the field, like the CLU that pushes nil
// (TF-Bus 2.0 branch); a writable one reads luaL_checknumber.  false = not a field of AnalogIN.
bool set_field(lua_State *state, SlotState &s, int index, int arg)
{
  switch (ain::feature_access(index))
  {
  case ain::Access::ReadOnly:
    return true;
  case ain::Access::Writable:
    ain::set_feature(s.ain, index, luaL_checknumber(state, arg));
    return true;
  default:
    return false;
  }
}

// push callback: the computed features; false for an index without a field (host reads the cell).
bool push_ain(lua_State *state, int index)
{
  int slot = -1;
  const SlotState *s = self_state(state, Kind::AnalogIn, slot);
  double value = 0.0;
  if (s == nullptr || !ain::get_feature(s->ain, index, value))
  {
    return false;
  }
  lua_pushnumber(state, value);
  return true;
}

// write callback: obj:set(index, value); StatisticState (7) and Load (8) are typed cells (module_logic typed_cells,
// Z-844).
bool write_ain(lua_State *state, int index)
{
  if (write_typed_cell(state, module_logic::typed_cells::kAnalogIn, index))
  {
    return true;
  }
  int slot = -1;
  SlotState *s = self_state(state, Kind::AnalogIn, slot);
  return s != nullptr && set_field(state, *s, index, 3);
}

// execute callback: lAnalogINClass_Methods (SetScale, SetSensitivity, SetInertia, SetMin, SetMax for methods 0-4,
// module_logic analog_in::method_feature).  SetInertia sets a field that only TF-Bus 1.0 modules read, so on
// ANALOG_DIN (TF-Bus 2.0) it has no effect.  OM calls the XML methods of type "set" through obj:set(), not execute.
// Returns nil.
int execute_ain(lua_State *state)
{
  const auto method = static_cast<int>(luaL_checkinteger(state, 2));
  int slot = -1;
  SlotState *s = self_state(state, Kind::AnalogIn, slot);
  const int feature = ain::method_feature(method);
  if (s != nullptr && feature >= 0)
  {
    set_field(state, *s, feature, 3);
  }
  lua_pushnil(state);
  return 1;
}

// seed callback: Load (8) starts as the float 0.0 (lmeasure_load ann:160280); the other cells as integers.
void seed_ain(grenton::runtime::FeatureCell &cell, int index)
{
  seed_typed_cell(cell, module_logic::typed_cells::kAnalogIn, index);
}

// construct callback: module SN, number and the lAnalogINClass_Init start values.
void construct_ain(lua_State *state, int slot)
{
  construct_value(state, slot, Kind::AnalogIn);
}

// construct callback of a PowerSupplyVoltage: an AnalogIN marked as the module supply (reported by
// report_supply_voltages); Value reads 0.0 until that report like the CLU before the module's first STATUS.
void construct_supply(lua_State *state, int slot)
{
  construct_value(state, slot, Kind::AnalogIn);
  SlotState *s = slot_state(slot);
  if (s != nullptr)
  {
    s->supply = true;
  }
}

constexpr grenton::runtime::ClassPlugin kAnalogIn{
    .class_id = 12,
    .name = "AnalogIN",
    .features = kAinFeatures,
    .feature_count = sizeof kAinFeatures / sizeof kAinFeatures[0],
    .seed = &seed_ain,
    .write = &write_ain,
    .push = &push_ain,
    .execute = &execute_ain,
    .construct = &construct_ain,
};

constexpr grenton::runtime::ClassPlugin kIo8Voltage{
    .class_id = 12,
    .name = "PowerSupplyVoltage",
    .features = kIo8VoltageFeatures,
    .feature_count = sizeof kIo8VoltageFeatures / sizeof kIo8VoltageFeatures[0],
    .seed = &seed_ain,
    .write = &write_ain,
    .push = &push_ain,
    .execute = &execute_ain,
    .construct = &construct_supply,
};

constexpr grenton::runtime::ClassPlugin kMiniVoltage{
    .class_id = 12,
    .name = "PowerSupplyVoltage",
    .features = kMiniVoltageFeatures,
    .feature_count = sizeof kMiniVoltageFeatures / sizeof kMiniVoltageFeatures[0],
    .seed = &seed_ain,
    .write = &write_ain,
    .push = &push_ain,
    .execute = &execute_ain,
    .construct = &construct_supply,
};

} // namespace

// The AnalogIN plugin of ANALOG_DIN (chosen by class12_variant).
const grenton::runtime::ClassPlugin &analog_in_plugin()
{
  return kAnalogIn;
}

// The PowerSupplyVoltage plugin of IO_MODULE_DIN_8 (chosen by class12_variant).
const grenton::runtime::ClassPlugin &io8_voltage_plugin()
{
  return kIo8Voltage;
}

// The PowerSupplyVoltage plugin of DIGITAL_INPUT_MINI_FM (chosen by class12_variant).
const grenton::runtime::ClassPlugin &mini_voltage_plugin()
{
  return kMiniVoltage;
}

} // namespace detail

// Finds AnalogIN `number` of module `sn` and applies the report with its events.
void apply_analog_input(lua_State *state, std::uint32_t sn, std::uint8_t number, std::uint32_t hundredths)
{
  if (state == nullptr)
  {
    return;
  }
  const int slot = grenton::runtime::find_module_element(state, module_logic::analog_in::kClass, sn, number);
  detail::SlotState *s = detail::slot_state(slot);
  if (s == nullptr || s->kind != detail::Kind::AnalogIn)
  {
    return;
  }
  LuaFeatureHost host{state};
  module_logic::analog_in::report(host, slot, s->ain, hundredths);
}

// Every slot holding a PowerSupplyVoltage AnalogIN gets the report with its events.
void report_supply_voltages(lua_State *state, std::uint32_t hundredths)
{
  report_supply_voltage(state, 0, hundredths);
}

// The supply objects of module `sn` (0 = of every module).
void report_supply_voltage(lua_State *state, std::uint32_t sn, std::uint32_t hundredths)
{
  if (state == nullptr)
  {
    return;
  }
  // Table positions in slot order (detail::slot_entry), the count read again every step (an event could create an
  // object).
  LuaFeatureHost host{state};
  for (std::size_t i = 0; i < detail::slot_count(); ++i)
  {
    int slot = -1;
    detail::SlotState *s = detail::slot_entry(i, slot);
    if (s == nullptr)
    {
      continue;
    }
    const bool of_module = sn == 0 || grenton::runtime::slot_address(state, slot) == sn;
    if (s->kind == detail::Kind::AnalogIn && s->supply && of_module)
    {
      module_logic::analog_in::report(host, slot, s->ain, hundredths);
    }
  }
}

} // namespace modules_objects::value_io
