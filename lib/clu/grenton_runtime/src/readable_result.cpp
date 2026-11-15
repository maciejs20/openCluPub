// One Lua value written as the text of a req: answer (F-32, see readable_result.h): the Lua value is mapped to a
// ReadableValue and written by the Lua-free formatter of clu_engine_core (readable_value.h), the one both engines
// use.  Pure logic, tested natively.

#include "readable_result.h"

#include <cstdint>

#include "readable_value.h"

namespace grenton::runtime
{
namespace
{

// The value at `slot` as the formatter sees it: nil, boolean, number (an integer through the double, like the CLU),
// string, or any other type as a reference with its type name and pointer.
ReadableValue readable_of(lua_State *state, int slot)
{
  const int kind = lua_type(state, slot);
  switch (kind)
  {
  case LUA_TNIL:
    return readable_nil();
  case LUA_TBOOLEAN:
    return readable_boolean(lua_toboolean(state, slot) != 0);
  case LUA_TNUMBER:
    return readable_number(static_cast<double>(lua_tonumber(state, slot)));
  case LUA_TSTRING:
  {
    std::size_t len = 0;
    const char *text = lua_tolstring(state, slot, &len);
    return readable_string(text, len);
  }
  default:
    return readable_reference(lua_typename(state, kind),
                              reinterpret_cast<std::uintptr_t>(lua_topointer(state, slot)));
  }
}

} // namespace

// Writes the value at `index` of `state` into `out` (`cap` bytes, always terminated); false for a null state or buffer,
// or a value that does not fit.
bool format_readable(lua_State *state, int index, char *out, std::size_t cap)
{
  if (out != nullptr && cap > 0)
  {
    out[0] = '\0';
  }
  if (state == nullptr || out == nullptr || cap == 0)
  {
    return false;
  }
  return format_readable_value(readable_of(state, lua_absindex(state, index)), out, cap) >= 0;
}

} // namespace grenton::runtime
