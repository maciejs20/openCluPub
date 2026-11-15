#pragma once

// One Lua value written as the text of a req: answer (F-32).
// A number with an integral value (also a float such as 2.0, 1e15 or +-inf, saturated to int64 like the CLU's
// __aeabi_d2lz, Z-588) as %lld, any other number as %.2f, booleans and nil as words, strings without quotes, the rest
// as "type: <pointer as bare lower-case hex>" (Z-589).
// Several results at once and the text of a run error are not assembled here: F-32 describes one value, and the
// frame of an error was not measured.  The text itself is written by format_readable_value of clu_engine_core
// (readable_value.h), shared with the static engine.  Pure logic, any thread holding the Lua state.

#include <climits>
#include <cstddef>

// <climits> before lua.hpp: on the ESP <limits.h> lacks LLONG_MAX, which Lua 5.3 needs.
#include "lua.hpp"

namespace grenton::runtime
{

// Writes the value at `index` into `out`; false when it does not fit or an argument is invalid (`out` is then empty
// when cap > 0).
bool format_readable(lua_State *state, int index, char *out, std::size_t cap);

} // namespace grenton::runtime
