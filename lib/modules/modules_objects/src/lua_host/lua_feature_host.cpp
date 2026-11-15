// Purpose: LuaFeatureHost (see lua_feature_host.h): each call maps onto the Vm slot access of grenton_runtime
// (class_catalog.h); events are queued by the Vm and their handlers run after the current Lua call.  Grenton task
// only.

// <climits> before lua.hpp: luaconf.h needs LLONG_MAX to pick the 64-bit lua_Integer.
#include <climits>

#include "lua.hpp"

#include "lua_host/lua_feature_host.h"

#include "class_catalog.h"

namespace modules_objects
{
namespace
{

// Class number of the CLU object (OBJECT:new(0, ...)).
constexpr int kCluClass = 0;

} // namespace

// Integer feature cell of the slot.
bool LuaFeatureHost::read_int(int slot, int feature, std::int64_t &value)
{
  return grenton::runtime::read_int_feature(state_, slot, feature, value);
}

// Stores an integer feature cell.
bool LuaFeatureHost::write_int(int slot, int feature, std::int64_t value)
{
  return grenton::runtime::write_int_feature(state_, slot, feature, value);
}

// Stores a float feature cell (pushed as a Lua number).
bool LuaFeatureHost::write_number(int slot, int feature, double value)
{
  return grenton::runtime::write_float_feature(state_, slot, feature, value);
}

// Queues the event without an argument table.
void LuaFeatureHost::raise(int slot, int event)
{
  grenton::runtime::raise_event(state_, slot, event);
}

// Queues the event with {1 = integer}.
void LuaFeatureHost::raise_int(int slot, int event, std::int64_t arg)
{
  grenton::runtime::raise_event_with_int(state_, slot, event, arg);
}

// Queues the event with {1 = number}.
void LuaFeatureHost::raise_number(int slot, int event, double arg)
{
  grenton::runtime::raise_event_with_number(state_, slot, event, arg);
}

// Host clock of the Vm.
std::uint32_t LuaFeatureHost::now_ms()
{
  return grenton::runtime::host_now(state_);
}

// Module SN kept in the slot address by the construct callback.
std::uint32_t LuaFeatureHost::module_sn(int slot)
{
  return grenton::runtime::slot_address(state_, slot);
}

// Element number kept next to the address.
std::uint8_t LuaFeatureHost::element_number(int slot)
{
  return grenton::runtime::slot_number(state_, slot);
}

// Element lookup by (class, SN, number).
int LuaFeatureHost::find_element(int class_id, std::uint32_t sn, std::uint8_t number)
{
  return grenton::runtime::find_module_element(state_, class_id, sn, number);
}

// The first CLU object of the script; 0 when there is none or the feature is missing.
double LuaFeatureHost::clu_feature(int feature)
{
  int clu_slot = -1;
  double value = 0.0;
  if (grenton::runtime::collect_class_slots(state_, kCluClass, &clu_slot, 1) == 1)
  {
    grenton::runtime::read_float_feature(state_, clu_slot, feature, value);
  }
  return value;
}

// Reads the argument of the kind the typed cell takes, then stores it through the module logic.
bool write_typed_cell(lua_State *state, const module_logic::typed_cells::Layout &layout, int index)
{
  namespace tc = module_logic::typed_cells;
  const tc::Arg arg = tc::arg_kind(layout, index);
  if (arg == tc::Arg::None)
  {
    return false;
  }
  const double number = arg == tc::Arg::Number ? luaL_checknumber(state, 3) : 0.0;
  const std::int64_t integer = arg == tc::Arg::Integer ? static_cast<std::int64_t>(luaL_checkinteger(state, 3)) : 0;
  LuaFeatureHost host{state};
  tc::store(host, layout, grenton::runtime::self_slot(state), index, number, integer);
  return true;
}

// Load starts as the float 0.0 like lmeasure_load reads it.
void seed_typed_cell(grenton::runtime::FeatureCell &cell, const module_logic::typed_cells::Layout &layout, int index)
{
  if (module_logic::typed_cells::float_cell(layout, index))
  {
    cell.is_int = false;
    cell.number = 0.0;
  }
}

} // namespace modules_objects
