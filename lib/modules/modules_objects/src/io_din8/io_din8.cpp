// IO_MODULE_DIN_8 plugin: the Lua adapter of the DOUT, DIN and PowerSupplyVoltage classes.
//
// The CLU behaviour of DOUT (output switching, timed returns, module report on the next tick, hidden voltage/overload
// features) and DIN (TF-Bus gate, InputType, press timing, Inertion, module RESET) is lib/modules/module_logic
// (io8.h), shared with the static engine; this file binds it to the Vm: it reads the Lua arguments like the CLU
// (luaL_checknumber / luaL_checkinteger, so a wrong type raises the same Lua error), stores the module SN and
// element number of every element, seeds the feature cells, registers the class tables, the tick and the reset hook,
// and passes every call to the core with a LuaFeatureHost.
//
// PowerSupplyVoltage: class 12 for a module other than IO_MODULE_DIN_8, DIGITAL_INPUT_MINI_FM and ANALOG_DIN
//      (those get AnalogIN objects from value_io::class12_variant); its features are plain cells.
//
// All functions in this file run on the grenton task.

// <climits> before lua.hpp: luaconf.h needs LLONG_MAX to pick the 64-bit lua_Integer.
#include <climits>
#include <cstddef>

#include "lua.hpp"

#include "io_din8/io_din8.h"

#include "feature_tables.h"
#include "io8.h"
#include "lua_host/lua_feature_host.h"

#include "class_catalog.h"
#include "xml_tables.h"

#include <cstdint>

namespace modules_objects::io_din8
{
namespace
{

namespace io8 = module_logic::io8;

// construct callback: stores the module SN and the element number in the Vm slot.  om.lua builds elements as
// OBJECT:new(class_id, mm_<SN>, number, name) (docs/grenton.md F-36): argument 3 is the module object (class 2) and
// the SN is read from it; argument 4 is the number of the element within its class.  An element whose third argument
// is not a module object keeps SN 0, so the bridge never reaches it.
void construct_io(lua_State *state, int slot)
{
  std::uint32_t sn = 0;
  if (!grenton::runtime::module_object_sn(state, 3, sn))
  {
    return;
  }
  const std::uint8_t number = lua_isnumber(state, 4) ? static_cast<std::uint8_t>(lua_tointeger(state, 4)) : 0u;
  grenton::runtime::set_slot_address(state, slot, sn);
  grenton::runtime::set_slot_number(state, slot, number);
}

// construct callback for DIN: marks the slot as a DIN (so the tick counts it) and stores the module SN and number
// like construct_io.
void construct_din(lua_State *state, int slot)
{
  io8::din_construct(slot);
  construct_io(state, slot);
}

// write callback for DOUT.  Value (0): read with luaL_checknumber like lDoutClass_Value (a non-number raises a Lua
// error).  Hidden features: 3 SetVoltageType (`(uint32)luaL_checkinteger`), 4 SetVoltageValue
// (`(float)luaL_checknumber`), 7 Overload (luaL_checknumber); 5 Power and 8 Frequency are read-only in the CLU
// (set → nil, no change).  The typed cells 1 StatisticState, 2 Load and 6 DistributedLogicGroup take their CLU
// argument check and conversion (module_logic typed_cells, Z-844).  Returns false for the other features (the host
// writes their cells).
bool write_dout(lua_State *state, int index)
{
  const int slot = grenton::runtime::self_slot(state);
  LuaFeatureHost host{state};
  switch (index)
  {
  case io8::kValue:
    io8::dout_write_value(host, slot, luaL_checknumber(state, 3));
    return true;
  case io8::kFeatVoltageType:
    io8::dout_set_voltage_type(host, slot, static_cast<std::uint32_t>(luaL_checkinteger(state, 3)));
    return true;
  case io8::kFeatVoltageValue:
    io8::dout_set_voltage_value(host, slot, static_cast<float>(luaL_checknumber(state, 3)));
    return true;
  case io8::kFeatOverload:
    io8::dout_set_overload(host, slot, luaL_checknumber(state, 3));
    return true;
  case io8::kFeatPower:
  case io8::kFeatFrequency:
    return true;
  default:
    return write_typed_cell(state, module_logic::typed_cells::kDout, index);
  }
}

// push callback for DOUT: Frequency (8) is the CLU VoltageFrequency as an integer; everything else is a cell.
bool push_dout(lua_State *state, int index)
{
  if (index != io8::kFeatFrequency)
  {
    return false;
  }
  LuaFeatureHost host{state};
  lua_pushinteger(state, static_cast<lua_Integer>(io8::dout_frequency(host)));
  return true;
}

// Control function of DOUT (lDoutClass_Control, us:4994), used by a Thermostat bound to this output.
void control_dout(lua_State *state, int slot, float value)
{
  LuaFeatureHost host{state};
  io8::dout_control(host, slot, value);
}

// execute callback for DOUT: DOUT:execute(method, arg) with method 0 = Switch, 1 = SwitchOn, 2 = SwitchOff (time
// taken as uint32 like `(uint_32)luaL_checkinteger` in the CLU, so a negative time becomes a very long one: -1 →
// 4294967295 ms; a missing time is a Lua error "number expected, got no value", lDoutClass_Switch ann:119932,
// dump 0x999e4), 3 = SetVoltageType, 4 = SetVoltageValue (argument 3 like their set()).  The method number is the
// uint8 of luaL_checkinteger and a number past the 5 entries of lDoutClass_Methods answers nil without reading an
// argument (lBaseClass_Execute dump 271700-271760, asm 0x97284-0x972e0 `UXTB` / `CMP` methods_number; 5.15.24
// ann:117545): 256 is Switch, 5 and 255 change nothing.  Returns nil.
int execute_dout(lua_State *state)
{
  const int method = static_cast<std::uint8_t>(luaL_checkinteger(state, 2));
  const int slot = grenton::runtime::self_slot(state);
  if (method == io8::kMethodSetVoltageType || method == io8::kMethodSetVoltageValue)
  {
    if (slot >= 0)
    {
      write_dout(state, method == io8::kMethodSetVoltageType ? io8::kFeatVoltageType : io8::kFeatVoltageValue);
    }
    lua_pushnil(state);
    return 1;
  }
  const bool timed = method == io8::kMethodSwitch || method == io8::kMethodSwitchOn || method == io8::kMethodSwitchOff;
  const std::uint32_t time_ms = timed ? static_cast<std::uint32_t>(luaL_checkinteger(state, 3)) : 0u;
  LuaFeatureHost host{state};
  io8::dout_execute(host, slot, method, time_ms);
  lua_pushnil(state);
  return 1;
}

// seed callback for DOUT: the hidden VoltageValue (4), Power (5) and Overload (7) are numbers (float in the CLU),
// starting at 0.0 (lDoutClass_Init), and so is Load (2, lmeasure_load ann:160280); the other cells are integers.
void seed_dout(grenton::runtime::FeatureCell &cell, int index)
{
  if (io8::dout_number_feature(index))
  {
    cell.is_int = false;
    cell.number = 0.0;
  }
  seed_typed_cell(cell, module_logic::typed_cells::kDout, index);
}

// seed callback for DIN: the start values of lDinClass_Init (HoldDelay 1000 ms, HoldInterval 500 ms, F-70); all
// other features start at 0, Load (5) as the float 0.0 (lmeasure_load ann:160280).
void seed_din(grenton::runtime::FeatureCell &cell, int index)
{
  double value = 0.0;
  if (io8::din_start_value(index, value))
  {
    cell.number = value;
  }
  seed_typed_cell(cell, module_logic::typed_cells::kDin, index);
}

// write callback for DIN.  Inertion (1): `luaL_checknumber` (_lDinClass_SetInertion).  InputType (7, hidden):
// `luaL_checkinteger` (lDinClass_input_type).  HoldDelay (2), HoldInterval (3), StatisticState (4), Load (5) and
// DistributedLogicGroup (6) are typed cells (module_logic typed_cells, Z-844).  false for the other features (cells).
bool write_din(lua_State *state, int index)
{
  if (index != io8::kFeatInertion && index != io8::kFeatInputType)
  {
    return write_typed_cell(state, module_logic::typed_cells::kDin, index);
  }
  const int slot = grenton::runtime::self_slot(state);
  LuaFeatureHost host{state};
  if (index == io8::kFeatInertion)
  {
    io8::din_set_inertion(host, slot, luaL_checknumber(state, 3));
    return true;
  }
  io8::din_set_input_type(host, slot, luaL_checkinteger(state, 3));
  return true;
}

// tick callback: one CLU timer step of the DOUT reports and returns and the DIN press counters.
void tick(lua_State *state)
{
  LuaFeatureHost host{state};
  io8::tick(host);
}

// Reset callback: clears the per-slot state of the old script (module_logic reset_state).
void reset_state()
{
  io8::reset_state();
}

// The DOUT and DIN feature tables (XML plus the hidden class features) are module_logic feature_tables.h.
using module_logic::tables::kDinFeatures;
using module_logic::tables::kDoutFeatures;

// Adds the class callbacks and the extended feature tables of DOUT and DIN to `plugin`; the class 12 stays plain.
// Every IO class stores (SN, number) so apply_din_input and the DOUT change callback can look up the slot.
void add_class_callbacks(grenton::runtime::ClassPlugin &plugin)
{
  if (plugin.class_id == io8::kDoutClass)
  {
    plugin.features = kDoutFeatures;
    plugin.feature_count = sizeof kDoutFeatures / sizeof kDoutFeatures[0];
    plugin.construct = &construct_io;
    plugin.seed = &seed_dout;
    plugin.write = &write_dout;
    plugin.push = &push_dout;
    plugin.execute = &execute_dout;
    plugin.control = &control_dout;
  }
  else if (plugin.class_id == io8::kDinClass)
  {
    plugin.features = kDinFeatures;
    plugin.feature_count = sizeof kDinFeatures / sizeof kDinFeatures[0];
    plugin.construct = &construct_din;
    plugin.seed = &seed_din;
    plugin.write = &write_din;
  }
}

} // namespace

// --- Public API (forwarders to module_logic::io8 and the Lua entry points) ---

// The return value rule of module_logic.
int dout_return_value(int method, int before)
{
  return io8::dout_return_value(method, before);
}

// The module time rule of module_logic.
std::uint32_t dout_module_time_ms(std::uint32_t t)
{
  return io8::dout_module_time_ms(t);
}

// Sets the DOUT-change callback (the output hook of module_logic).
void set_dout_change_cb(void (*cb)(std::uint32_t sn, std::uint8_t port_index, std::int32_t value))
{
  io8::set_output_cb(cb);
}

// Sets the DIN Inertion callbacks (the Inertion hooks of module_logic).
void set_din_inertia_cb(void (*cb)(std::uint32_t sn, std::uint8_t din_number, std::uint8_t byte), void (*reset)())
{
  io8::set_inertia_cb(cb, reset);
}

// Injects the PSRAM allocator for the DOUT and DIN per-slot arrays (Z-117).
void set_io_allocator(void *(*allocate)(std::size_t bytes, const char *name))
{
  io8::set_allocator(allocate);
}

// Sets the number of entries of the per-slot DOUT/DIN arrays (clamped to 1..kVmSlotCap, only before allocation).
void set_io_slot_count(int slots)
{
  io8::set_slot_count(slots);
}

// Number of entries of the per-slot DOUT/DIN arrays.
int io_slot_count()
{
  return io8::slot_count();
}

// Injects the one-shot warning callback for allocation failures in register_plugin() (Z-117).
void set_io_alloc_warn(void (*warn)(const char *msg))
{
  io8::set_alloc_warn(warn);
}

// True when an array register_plugin() asked for is missing.
bool io_alloc_failed()
{
  return io8::alloc_failed();
}

// Applies a DIN port-input event through module_logic.  `edge_count` is not used: the CLU has no edge counter (Z-21).
void apply_din_input(lua_State *state, std::uint32_t sn, std::uint8_t port_index, bool value,
                     [[maybe_unused]] std::uint8_t edge_count)
{
  if (state == nullptr)
  {
    return;
  }
  LuaFeatureHost host{state};
  io8::apply_din_input(host, sn, port_index, value);
}

// RESET of module `sn` through module_logic.
void reset_module(lua_State *state, std::uint32_t sn)
{
  if (state == nullptr)
  {
    return;
  }
  LuaFeatureHost host{state};
  io8::reset_module(host, sn);
}

// Runs the due module deadlines through module_logic.
void poll_outputs(lua_State *state, std::uint32_t now_ms)
{
  if (state == nullptr)
  {
    return;
  }
  LuaFeatureHost host{state};
  io8::poll_outputs(host, now_ms);
}

// Smallest time to a module deadline; UINT32_MAX without a Lua state.
std::uint32_t outputs_left_ms(lua_State *state, std::uint32_t now_ms)
{
  if (state == nullptr)
  {
    return UINT32_MAX;
  }
  return io8::outputs_left_ms(now_ms);
}

// Registers the DIN, DOUT and PowerSupplyVoltage classes, the IO_MODULE_DIN_8 module, the tick and the reset hook.
// Allocates the per-slot DOUT/DIN arrays eagerly (Z-117); on failure they are warned once and the objects work
// without timed returns or press timing.  Returns false when the catalogue is full or a class is already taken.
bool register_plugin()
{
  io8::allocate();

  using grenton::gen::module_2_0_IO_MODULE_DIN_8_fv02_02::kModuleName;
  using grenton::gen::module_2_0_IO_MODULE_DIN_8_fv02_02::kObjects;
  using grenton::gen::module_2_0_IO_MODULE_DIN_8_fv02_02::kObjectsCount;
  using grenton::gen::module_2_0_IO_MODULE_DIN_8_fv02_02::kTypeId;
  if (kObjectsCount == 0)
  {
    return false;
  }
  for (std::size_t i = 0; i < kObjectsCount; ++i)
  {
    grenton::runtime::ClassPlugin plugin;
    plugin.class_id = kObjects[i].class_id;
    plugin.name = kObjects[i].name;
    plugin.features = kObjects[i].features;
    plugin.feature_count = kObjects[i].feature_count;
    add_class_callbacks(plugin);
    if (!grenton::runtime::register_class(plugin))
    {
      return false;
    }
  }
  const grenton::runtime::ModulePlugin module{
      .name = kModuleName,
      .type_id = kTypeId,
      .fw_type = kObjects[0].fw_type,
      .fw_api_ver = kObjects[0].fw_api_ver,
  };
  return grenton::runtime::register_module(module) && grenton::runtime::register_tick(&tick) &&
         grenton::runtime::register_reset(&reset_state);
}

} // namespace modules_objects::io_din8
