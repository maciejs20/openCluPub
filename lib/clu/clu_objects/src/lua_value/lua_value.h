#pragma once

// Purpose: Lua helpers of the CLU objects that bind to other objects or to Lua expressions (Thermostat Source,
// Control and fans): the `_fresk` evaluator (luaHlp_evalLuaStringValue, us:354), luaHlp_getLuaValue (us:374) and
// luaHlp_GetPropertyAccess (us:440-466).  The global `_fresk` stays visible to scripts and is shared by every
// evaluation, like on the CLU.
// Grenton task only (Lua).  Every function leaves the stack as documented: values it pushes are named, nothing
// else stays behind.

#include <cstddef>
#include <cstdint>

struct lua_State;

namespace clu_objects::lua_value
{

// Result of get_value() (luaHlp_getLuaValue).
enum class GetResult : std::int8_t
{
  EvalError = -1,
  Ok = 0,
  NeedUpdate = 1,
};

// Evaluates `expr` as "_fresk = " .. expr: luaL_loadstring (its result is not checked, so a syntax error makes
// the call fail with "attempt to call a string value"), lua_pcall with all results dropped.  Returns the pcall
// status (0 = LUA_OK); on success the value is in the global `_fresk`.  Pushes nothing.
int eval_string(lua_State *state, const char *expr, std::size_t len);

// Code of a failed property access, pushed by property_access() as a Lua float (lua_pushnumber).
enum class AccessCode : std::uint8_t
{
  Ok = 0,
  NotTable = 1,
  NotObject = 2,
  NotIndex = 3,
};

// luaHlp_GetPropertyAccess of the value at `index`: a table {OBJECT, index}.  On success returns Ok with the
// object slot in `slot` and (uint32) of element 2 in `prop`, pushes nothing; with `get_value` it pushes the
// property value read through obj:get(prop) (nil when the getter fails).  On failure it pushes the code as a
// number and returns it: not a table 1, element 1 not a CLU object 2, element 2 not a number 3.
AccessCode property_access(lua_State *state, int index, bool get_value, int &slot, std::uint32_t &prop);

// luaHlp_getLuaValue of the value at absolute stack `index`; always pushes one value (the result, nil on
// EvalError):
// - a string is evaluated with `_fresk`; error -> EvalError; success -> the string at `index` is replaced by the
//   table {eval = <compiled chunk>, last_val = <result>} (last_val only with `save_update`), NeedUpdate;
// - a table with `eval`: the chunk runs (its status ignored, so a runtime error leaves the stale `_fresk`) and
//   `_fresk` is the result; with `save_update` a result not rawequal to last_val is stored, NeedUpdate, else Ok;
// - any other value: property_access with get_value; failure -> EvalError (its code is dropped), else Ok.
GetResult get_value(lua_State *state, int index, bool save_update);

// Reads object `slot`'s property `prop` through obj:get(prop) where the object is the userdata held by registry
// reference `object_ref`; pushes the value (nil when the call fails).
void push_property(lua_State *state, int object_ref, std::uint32_t prop);

} // namespace clu_objects::lua_value
