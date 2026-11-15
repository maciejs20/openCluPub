// ONEW_SENSOR objects (class 23, l1WireClass of the CLU) of a 1-Wire sensor: features read from the
// slot fields (lib/modules/value_events), setters and the report entry point of the 1-Wire data sources
// (src/plugins/onewire and src/plugins/mqtt, through grenton::post_port_value): a reading or a loss passes the
// model of the sensor's hub module (value_events hub_report.h), whose value and state records go to the object
// like TFBus_2_0_Action_one_wire_value (N:151880, vector 2) and TFBus_2_0_Action_state_report (N:151918,
// vector 9).  The behaviour is lib/modules/module_logic one_wire.h; this file keeps the Lua argument checks, the
// class table and the registration.  grenton task only.

// <climits> before lua.hpp: luaconf.h needs LLONG_MAX to pick the 64-bit lua_Integer.
#include <climits>
#include <cstdint>

#include "lua.hpp"

#include "value_io/value_io.h"

#include "value_io/internal.h"

#include "lua_host/lua_feature_host.h"
#include "one_wire.h"

#include "class_catalog.h"
#include "xml_tables.h"

namespace modules_objects::value_io
{
namespace detail
{
namespace
{

namespace ve = grenton::value_events;

namespace ow = module_logic::one_wire;

// push callback: the module_logic read (nil, a number or an integer).  false = StatisticState (host reads the cell).
bool push_ow(lua_State *state, int index)
{
  int slot = -1;
  const SlotState *s = self_state(state, Kind::OneWire, slot);
  if (s == nullptr)
  {
    return false;
  }
  const ow::Value v = ow::get_feature(s->ow, index);
  switch (v.type)
  {
  case ow::ValueType::Nil: lua_pushnil(state); return true;
  case ow::ValueType::Number: lua_pushnumber(state, v.number); return true;
  case ow::ValueType::Integer: lua_pushinteger(state, static_cast<lua_Integer>(v.integer)); return true;
  default: return false;
  }
}

// write callback: Threshold, MinValue, MaxValue take the number (Lua argument check here); the read-only features
// take nothing (the CLU pushes nil); StatisticState goes to the cell (false).
bool write_ow(lua_State *state, int index)
{
  int slot = -1;
  SlotState *s = self_state(state, Kind::OneWire, slot);
  if (s == nullptr)
  {
    return false;
  }
  switch (ow::feature_access(index))
  {
  case ow::Access::ReadOnly: return true;
  case ow::Access::Writable: ow::set_feature(s->ow, index, luaL_checknumber(state, 3)); return true;
  default: return false;
  }
}

// construct callback: module SN (the sensor's own SN), number 0 and the l1WireClass_Init start values.
void construct_ow(lua_State *state, int slot)
{
  construct_value(state, slot, Kind::OneWire);
}

constexpr grenton::runtime::ClassPlugin kOneWire{
    .class_id = ow::kClass,
    .name = "ONEW_SENSOR",
    .features = grenton::gen::module_one_wire_fv03_28::kFw0Obj0Features,
    .feature_count = grenton::gen::module_one_wire_fv03_28::kFw0Obj0FeaturesCount,
    .write = &write_ow,
    .push = &push_ow,
    .construct = &construct_ow,
};

// State of the sensor object with serial number `sn` (number 0 on its own module), or nullptr.
SlotState *sensor(lua_State *state, std::uint32_t sn, int &slot)
{
  slot = state != nullptr ? grenton::runtime::find_module_element(state, ow::kClass, sn, 0) : -1;
  SlotState *s = slot_state(slot);
  return s != nullptr && s->kind == Kind::OneWire ? s : nullptr;
}

} // namespace

// The ONEW_SENSOR plugin.
const grenton::runtime::ClassPlugin &one_wire_plugin()
{
  return kOneWire;
}

} // namespace detail

// The sensor's slot, then the module_logic report path.
void apply_one_wire_report(lua_State *state, std::uint32_t sn, const OneWireReport &r)
{
  int slot = -1;
  detail::SlotState *s = detail::sensor(state, sn, slot);
  if (s == nullptr)
  {
    return;
  }
  LuaFeatureHost host{state};
  module_logic::one_wire::apply_report(host, slot, s->ow, s->hub, r);
}

} // namespace modules_objects::value_io
