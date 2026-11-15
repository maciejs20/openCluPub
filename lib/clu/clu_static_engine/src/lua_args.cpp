// Lua argument checks of the static engine (lua_args.h): the Lua 5.3 conversions of numbers and numeric strings.

#include "lua_args.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "lua_lexer.h"

namespace grenton::static_engine
{
namespace ss = grenton::static_script;

namespace
{

// lua_Number to lua_Integer when the float has an exact integer value inside the 64-bit range (luaV_tointeger with
// F2Ieq).
bool float_to_integer(double d, std::int64_t &out)
{
  if (!(d >= -9223372036854775808.0 && d < 9223372036854775808.0) || std::floor(d) != d)
  {
    return false;
  }
  out = static_cast<std::int64_t>(d);
  return true;
}

// The value of a numeral read by ss::string_number().
ss::Value number_value(const ss::Number &n)
{
  return n.kind == ss::NumKind::Integer ? int_value(n.integer) : float_value(n.number);
}

} // namespace

// "false", "true", "nil", a numeral, else the text (remote.cpp push_result).
ss::Value reply_value(std::string_view reply)
{
  if (reply == "false" || reply == "true")
  {
    return bool_value(reply == "true");
  }
  if (reply == "nil")
  {
    return nil_value();
  }
  const ss::Number n = ss::string_number(reply);
  return n.kind != ss::NumKind::Bad ? number_value(n) : text_value(reply);
}

// tonumber(v): numbers unchanged, a string through luaO_str2num, else nil (luaB_tonumber without a base).
ss::Value to_number(const ss::Value &v)
{
  if (v.kind == ss::ArgKind::Integer || v.kind == ss::ArgKind::Float)
  {
    return v;
  }
  if (v.kind != ss::ArgKind::String)
  {
    return nil_value();
  }
  const ss::Number n = ss::string_number(v.text);
  return n.kind != ss::NumKind::Bad ? number_value(n) : nil_value();
}

// Integer and float values convert; a string through its numeral; nil, booleans and Get do not.
bool check_number(const ss::Value &v, double &out)
{
  switch (v.kind)
  {
  case ss::ArgKind::Integer:
    out = static_cast<double>(v.integer);
    return true;
  case ss::ArgKind::Float:
    out = v.number;
    return true;
  case ss::ArgKind::String:
  {
    const ss::Number n = ss::string_number(v.text);
    if (n.kind == ss::NumKind::Bad)
    {
      return false;
    }
    out = n.kind == ss::NumKind::Integer ? static_cast<double>(n.integer) : n.number;
    return true;
  }
  default:
    return false;
  }
}

// An integer as it is; a float or numeric string only with an exact integer value.
bool check_integer(const ss::Value &v, std::int64_t &out)
{
  switch (v.kind)
  {
  case ss::ArgKind::Integer:
    out = v.integer;
    return true;
  case ss::ArgKind::Float:
    return float_to_integer(v.number, out);
  case ss::ArgKind::String:
  {
    const ss::Number n = ss::string_number(v.text);
    if (n.kind == ss::NumKind::Integer)
    {
      out = n.integer;
      return true;
    }
    return n.kind == ss::NumKind::Float && float_to_integer(n.number, out);
  }
  default:
    return false;
  }
}

// lua_isnumber: what check_number takes.
bool is_number(const ss::Value &v)
{
  double d = 0;
  return check_number(v, d);
}

// Only the integer subtype.
bool is_integer(const ss::Value &v)
{
  return v.kind == ss::ArgKind::Integer;
}

// A string as it is; a number as lua_tolstring writes it (LUAI_NUMFFORMAT "%.14g", ".0" added to an integral look).
bool check_string(const ss::Value &v, char (&buf)[kNumberTextMax], std::string_view &out)
{
  if (v.kind == ss::ArgKind::String)
  {
    out = v.text;
    return true;
  }
  int n = 0;
  if (v.kind == ss::ArgKind::Integer)
  {
    n = std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(v.integer));
  }
  else if (v.kind == ss::ArgKind::Float)
  {
    n = std::snprintf(buf, sizeof buf, "%.14g", v.number);
    // lua_Number2str: a text that looks like an integer gets ".0" (tostringbuff, lobject.c).
    if (n > 0 && std::strspn(buf, "-0123456789") == static_cast<std::size_t>(n) && n + 2 < static_cast<int>(sizeof buf))
    {
      buf[n++] = '.';
      buf[n++] = '0';
      buf[n] = '\0';
    }
  }
  else
  {
    return false;
  }
  out = std::string_view(buf, n > 0 ? static_cast<std::size_t>(n) : 0);
  return n > 0;
}

// Plain constructors of the result kinds.
ss::Value nil_value()
{
  return ss::Value{};
}

// A boolean result (integer 0/1 like the program's Boolean literal).
ss::Value bool_value(bool b)
{
  ss::Value v;
  v.kind = ss::ArgKind::Boolean;
  v.integer = b ? 1 : 0;
  return v;
}

// An integer result.
ss::Value int_value(std::int64_t i)
{
  ss::Value v;
  v.kind = ss::ArgKind::Integer;
  v.integer = i;
  return v;
}

// A float result.
ss::Value float_value(double d)
{
  ss::Value v;
  v.kind = ss::ArgKind::Float;
  v.number = d;
  return v;
}

// A text result (the view must outlive its use).
ss::Value text_value(std::string_view text)
{
  ss::Value v;
  v.kind = ss::ArgKind::String;
  v.text = text;
  return v;
}

} // namespace grenton::static_engine
