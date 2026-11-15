#pragma once

// Purpose: unwind probe of the Lua C-stack guard (lua_stack_guard::set_unwind_probe): tells whether a Lua error raised
// on a thread reaches a handler of that thread.  Pure read of the Lua state; called from the lua_lock hook on the
// thread that runs Lua (the grenton task).

// <climits> first: luaconf.h needs LLONG_MAX, which the Xtensa C <limits.h> hides from C++ without it.
#include <climits>

#include "lua.hpp"

namespace grenton::runtime
{

// True when `state` is not null and has an active error handler (errorJmp: a pcall or a resume in progress on it).
// A coroutine not yet resumed has none: a raise there would fall back to the main thread.
bool lua_can_unwind(lua_State *state);

} // namespace grenton::runtime
