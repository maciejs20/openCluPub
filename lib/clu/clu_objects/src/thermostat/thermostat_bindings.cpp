// Purpose: Thermostat (class 18) bindings: Source (lTermostatClass_Source, N:121323), Control
// (lTermostatClass_Control, N:121397) and the fan outputs 15..17 (N:121468) with their CLU return codes, and the
// vector-0 subscriptions of the Source objects.  A failed string set keeps the previous binding (A-36).

#include "thermostat/thermostat_internal.h"

#include "lua_value/lua_value.h"

#include "object_table.h"

#include <cstring>

namespace clu_objects::thermostat::detail
{
namespace
{

// Return codes of a binding set: Source string evaluation error, wrong type (Source), Control evaluation error.
constexpr int kCodeSourceEval = 3;
constexpr int kCodeSourceType = 1;
constexpr int kCodeControlEval = 1;
// Initial size of the subscription list (it doubles when full).
constexpr std::uint8_t kFirstSubs = 2;

// Releases the registry reference of `binding` (if any) and clears it.
void release(lua_State *state, Binding &binding)
{
  if (binding.ref != LUA_NOREF)
  {
    luaL_unref(state, LUA_REGISTRYINDEX, binding.ref);
  }
  binding = Binding{};
}

// Source set with a string: evaluated now (side effects included); EvalError -> 3, the old binding stays (A-36);
// else the {eval, last_val} table becomes the binding.
int set_source_string(lua_State *state, Thermostat &th)
{
  if (lua_value::get_value(state, kArg, true) == lua_value::GetResult::EvalError)
  {
    lua_pop(state, 1);
    lua_pushinteger(state, kCodeSourceEval);
    return 1;
  }
  lua_pop(state, 1);
  release(state, th.source);
  lua_pushvalue(state, kArg);
  th.source.ref = luaL_ref(state, LUA_REGISTRYINDEX);
  th.source.kind = BindKind::String;
  lua_pushnil(state);
  return 1;
}

// Source set with a table: {OBJECT, index}; a bad table answers the access code (a number), the binding stays;
// a good one binds the object and subscribes to its vector 0 (an older subscription is kept, H-10).
int set_source_table(lua_State *state, Thermostat &th)
{
  int slot = -1;
  std::uint32_t prop = 0;
  if (lua_value::property_access(state, kArg, false, slot, prop) != lua_value::AccessCode::Ok)
  {
    return 1;
  }
  release(state, th.source);
  lua_rawgeti(state, kArg, 1);
  th.source.ref = luaL_ref(state, LUA_REGISTRYINDEX);
  th.source.kind = BindKind::Object;
  th.source.slot = static_cast<std::int16_t>(slot);
  th.source.prop = prop;
  subscribe(th, slot);
  lua_pushnil(state);
  return 1;
}

// Binding of Control (`fan` -1) or of fan 0..2.
Binding &control_binding(Thermostat &th, int fan)
{
  return fan < 0 ? th.control : th.fans[fan];
}

// Control / fan set with a string: the first `%v` replaced by "0" (ReadableResult of 0.0) and evaluated now, so
// the output is switched off at set time; error -> 1 and the old binding stays (A-36); success keeps the text.
int set_control_string(lua_State *state, Thermostat &th, int fan)
{
  std::size_t len = 0;
  const char *text = lua_tolstring(state, kArg, &len);
  const char *mark = logic::find_v(text);
  const int base = lua_gettop(state);
  if (mark != nullptr)
  {
    lua_pushlstring(state, text, static_cast<std::size_t>(mark - text));
    lua_pushliteral(state, "0");
    lua_pushstring(state, mark + 2);
    lua_concat(state, 3);
  }
  else
  {
    lua_pushvalue(state, kArg);
  }
  std::size_t expr_len = 0;
  const char *expr = lua_tolstring(state, -1, &expr_len);
  const int status = lua_value::eval_string(state, expr, expr_len);
  lua_settop(state, base);
  if (status != LUA_OK)
  {
    lua_pushinteger(state, kCodeControlEval);
    return 1;
  }
  Binding &binding = control_binding(th, fan);
  release(state, binding);
  lua_pushvalue(state, kArg);
  binding.ref = luaL_ref(state, LUA_REGISTRYINDEX);
  binding.kind = BindKind::String;
  if (fan >= 0)
  {
    fan_set_present(th.fanc, fan);
  }
  lua_pushnil(state);
  return 1;
}

} // namespace

// Source set: string, table, or code 1 for any other type.
int set_source(lua_State *state, Thermostat &th)
{
  const int type = lua_type(state, kArg);
  if (type == LUA_TSTRING)
  {
    return set_source_string(state, th);
  }
  if (type == LUA_TTABLE)
  {
    return set_source_table(state, th);
  }
  lua_pushinteger(state, kCodeSourceType);
  return 1;
}

// Control / fan set: a string is evaluated, anything else must be {OBJECT, index} (the access code otherwise).
int set_control(lua_State *state, Thermostat &th, int fan)
{
  if (lua_type(state, kArg) == LUA_TSTRING)
  {
    return set_control_string(state, th, fan);
  }
  int slot = -1;
  std::uint32_t prop = 0;
  if (lua_value::property_access(state, kArg, false, slot, prop) != lua_value::AccessCode::Ok)
  {
    return 1;
  }
  Binding &binding = control_binding(th, fan);
  release(state, binding);
  binding.kind = BindKind::Object;
  binding.slot = static_cast<std::int16_t>(slot);
  // The property index of a Control binding is stored but never used (the control function takes the value).
  binding.prop = prop;
  if (fan >= 0)
  {
    fan_set_present(th.fanc, fan);
  }
  lua_pushnil(state);
  return 1;
}

// Appends `slot` to the subscriptions (duplicates kept, as every bind adds an internal handler on the CLU).
bool subscribe(Thermostat &th, int slot)
{
  if (th.sub_count == th.sub_cap)
  {
    const std::uint8_t cap = th.sub_cap == 0 ? kFirstSubs : static_cast<std::uint8_t>(th.sub_cap * 2);
    if (cap <= th.sub_cap)
    {
      return false;
    }
    auto *grown = static_cast<std::int16_t *>(object_table::allocate_zeroed(cap * sizeof(std::int16_t), "therm_subs"));
    if (grown == nullptr)
    {
      return false;
    }
    if (th.subs != nullptr)
    {
      std::memcpy(grown, th.subs, th.sub_count * sizeof(std::int16_t));
    }
    object_table::release(th.subs);
    th.subs = grown;
    th.sub_cap = cap;
  }
  th.subs[th.sub_count] = static_cast<std::int16_t>(slot);
  th.sub_count = static_cast<std::uint8_t>(th.sub_count + 1);
  return true;
}

} // namespace clu_objects::thermostat::detail
