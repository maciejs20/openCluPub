// Purpose: `_fresk` evaluator, luaHlp_getLuaValue and luaHlp_GetPropertyAccess of the CLU for the objects that
// bind to Lua expressions or object properties (Thermostat Source, Control, fans).  See lua_value.h.

// <climits> before lua.hpp: ESP limits.h lacks LLONG_MAX needed by Lua 5.3.
#include <climits>

#include "lua_value/lua_value.h"

#include "class_catalog.h"
#include "clu_number.h"

#include "lua.hpp"

namespace clu_objects::lua_value
{
namespace
{

// Name of the shared global of every evaluation (luaHlp_evalLuaStringValue).
constexpr const char *kFresk = "_fresk";
// Prefix of an evaluated expression.
constexpr const char *kPrefix = "_fresk = ";
// Fields of the table that replaces an evaluated string.
constexpr const char *kEvalField = "eval";
constexpr const char *kLastField = "last_val";

// Loads "_fresk = " .. <string on the top> (replacing that string by the chunk, or by the load error message,
// which the CLU does not check).
void load_fresk_chunk(lua_State *state)
{
  lua_pushstring(state, kPrefix);
  lua_insert(state, -2);
  lua_concat(state, 2);
  const char *code = lua_tostring(state, -1);
  luaL_loadstring(state, code);
  lua_remove(state, -2);
}

// Calls the chunk on the top (kept) with all results dropped; returns the pcall status.
int run_chunk_keep(lua_State *state)
{
  const int base = lua_gettop(state);
  lua_pushvalue(state, -1);
  const int status = lua_pcall(state, 0, LUA_MULTRET, 0);
  lua_settop(state, base);
  return status;
}

// Calls obj:get(prop) with the object at absolute `obj_index`; pushes the first result or nil.
void call_get(lua_State *state, int obj_index, std::uint32_t prop)
{
  const int base = lua_gettop(state);
  if (lua_getfield(state, obj_index, "get") != LUA_TFUNCTION)
  {
    lua_settop(state, base);
    lua_pushnil(state);
    return;
  }
  lua_pushvalue(state, obj_index);
  lua_pushinteger(state, static_cast<lua_Integer>(prop));
  if (lua_pcall(state, 2, 1, 0) != LUA_OK)
  {
    lua_settop(state, base);
    lua_pushnil(state);
  }
}

// Evaluates the string at absolute `index` and, on success, replaces it by the {eval, last_val} table; pushes
// the result (nil on error).
GetResult evaluate_string(lua_State *state, int index, bool save_update)
{
  const int base = lua_gettop(state);
  lua_pushvalue(state, index);
  load_fresk_chunk(state);
  if (run_chunk_keep(state) != LUA_OK)
  {
    lua_settop(state, base);
    lua_pushnil(state);
    return GetResult::EvalError;
  }
  // Stack: chunk.  Build the table, then leave only the result.
  lua_getglobal(state, kFresk);
  lua_newtable(state);
  lua_pushvalue(state, base + 1);
  lua_setfield(state, -2, kEvalField);
  if (save_update)
  {
    lua_pushvalue(state, base + 2);
    lua_setfield(state, -2, kLastField);
  }
  lua_replace(state, index);
  lua_remove(state, base + 1);
  return GetResult::NeedUpdate;
}

// Runs the `eval` chunk of the table at absolute `index` (status ignored) and pushes `_fresk`; with
// `save_update` compares and stores last_val.
GetResult evaluate_table(lua_State *state, int index, bool save_update)
{
  lua_getfield(state, index, kEvalField);
  run_chunk_keep(state);
  lua_pop(state, 1);
  lua_getglobal(state, kFresk);
  if (!save_update)
  {
    return GetResult::Ok;
  }
  lua_getfield(state, index, kLastField);
  const bool same = lua_rawequal(state, -1, -2) != 0;
  lua_pop(state, 1);
  if (same)
  {
    return GetResult::Ok;
  }
  lua_pushvalue(state, -1);
  lua_setfield(state, index, kLastField);
  return GetResult::NeedUpdate;
}

} // namespace

// "_fresk = " .. expr evaluated; returns the pcall status.
int eval_string(lua_State *state, const char *expr, std::size_t len)
{
  const int base = lua_gettop(state);
  lua_pushlstring(state, expr, len);
  load_fresk_chunk(state);
  const int status = run_chunk_keep(state);
  lua_settop(state, base);
  return status;
}

// Property access of {OBJECT, index} at `index`.
AccessCode property_access(lua_State *state, int index, bool get_value, int &slot, std::uint32_t &prop)
{
  const int at = lua_absindex(state, index);
  AccessCode code = AccessCode::Ok;
  const int base = lua_gettop(state);
  if (!lua_istable(state, at))
  {
    code = AccessCode::NotTable;
  }
  else
  {
    lua_rawgeti(state, at, 1);
    lua_rawgeti(state, at, 2);
    const int object = grenton::runtime::object_slot(state, base + 1);
    if (object < 0)
    {
      code = AccessCode::NotObject;
    }
    else if (lua_type(state, base + 2) != LUA_TNUMBER)
    {
      code = AccessCode::NotIndex;
    }
    else
    {
      slot = object;
      // (uint32) of the number, saturating like the ARM conversion (no range check of the index, hypothesis H-2).
      const double raw = static_cast<double>(lua_tonumber(state, base + 2));
      prop = grenton::runtime::clu_d2uiz(raw);
      if (get_value)
      {
        call_get(state, base + 1, prop);
        lua_replace(state, base + 1);
      }
      lua_settop(state, get_value ? base + 1 : base);
      return AccessCode::Ok;
    }
  }
  lua_settop(state, base);
  lua_pushnumber(state, static_cast<lua_Number>(static_cast<int>(code)));
  return code;
}

// luaHlp_getLuaValue of the value at absolute `index`.
GetResult get_value(lua_State *state, int index, bool save_update)
{
  const int at = lua_absindex(state, index);
  if (lua_type(state, at) == LUA_TSTRING)
  {
    return evaluate_string(state, at, save_update);
  }
  if (lua_istable(state, at))
  {
    lua_getfield(state, at, kEvalField);
    const bool has_eval = !lua_isnil(state, -1);
    lua_pop(state, 1);
    if (has_eval)
    {
      return evaluate_table(state, at, save_update);
    }
  }
  int slot = -1;
  std::uint32_t prop = 0;
  if (property_access(state, at, true, slot, prop) != AccessCode::Ok)
  {
    lua_pop(state, 1);
    lua_pushnil(state);
    return GetResult::EvalError;
  }
  return GetResult::Ok;
}

// obj:get(prop) of the userdata held by `object_ref`.
void push_property(lua_State *state, int object_ref, std::uint32_t prop)
{
  lua_rawgeti(state, LUA_REGISTRYINDEX, object_ref);
  const int obj = lua_gettop(state);
  call_get(state, obj, prop);
  lua_remove(state, obj);
}

} // namespace clu_objects::lua_value
