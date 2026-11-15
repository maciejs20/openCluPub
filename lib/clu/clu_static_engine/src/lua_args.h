#pragma once

// Argument checks of the static engine as the CLU's Lua setters and methods read their arguments (Lua 5.3, the
// luaL_check* calls of lDoutClass_Value, lDinClass_SetInertion, lAnalogINClass_*, l1WireClass_*, lLocalCluClass_*):
// luaL_checknumber, luaL_checkinteger, luaL_checkstring and lua_isnumber / lua_isinteger on the plain values of
// the static program (grenton::static_script::Value).  A check that would raise a Lua error returns false; the
// executor then stops the call like the Lua error does (no req: answer, the event body ends there).
// Pure functions; any task.

#include <cstddef>
#include <cstdint>

#include "req_grammar.h"

namespace grenton::static_engine
{

// Longest text of a number converted to a string (lua_Number2str "%.14g" plus ".0", or an integer).
constexpr std::size_t kNumberTextMax = 32;

// luaL_checknumber: a number, or a string Lua converts to a number (luaO_str2num: blanks around a numeral).
bool check_number(const grenton::static_script::Value &v, double &out);
// luaL_checkinteger: an integer, a float with an exact integer value, or such a numeric string.
bool check_integer(const grenton::static_script::Value &v, std::int64_t &out);
// lua_isnumber.
bool is_number(const grenton::static_script::Value &v);
// lua_isinteger: the value is of the integer subtype (not a float, not a string).
bool is_integer(const grenton::static_script::Value &v);
// luaL_checkstring / lua_tolstring: a string, or a number converted like Lua 5.3 (integers "%lld", floats "%.14g"
// with ".0" when the text looks like an integer) into `buf` (kNumberTextMax bytes); `out` views the text.
bool check_string(const grenton::static_script::Value &v, char (&buf)[kNumberTextMax], std::string_view &out);

// The value of a remote CLU's resp: text as the RemoteClu execute pushes it (clu_objects remote.cpp push_result,
// docs/clu-firmware/reference/overview.md 13.16): "false" / "true" booleans, "nil" nil, a numeral a number
// (lua_stringtonumber: integer or float), any other text a String viewing `reply`.
grenton::static_script::Value reply_value(std::string_view reply);
// tonumber(v) of Lua 5.3 without a base: a number as it is, a numeric string converted, anything else nil.
grenton::static_script::Value to_number(const grenton::static_script::Value &v);

// Value constructors of the call results.
grenton::static_script::Value nil_value();
grenton::static_script::Value bool_value(bool b);
grenton::static_script::Value int_value(std::int64_t i);
grenton::static_script::Value float_value(double d);
grenton::static_script::Value text_value(std::string_view text);

} // namespace grenton::static_engine
