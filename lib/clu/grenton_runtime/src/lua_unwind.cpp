// Unwind probe of the C-stack guard (see lua_unwind.h).  It reads lua_State::errorJmp, which only Lua's internal
// header lstate.h defines (the public API has no query for it); lstate.h is C, so it is included with C linkage.

#include "lua_unwind.h"

extern "C"
{
#include "lstate.h"
}

namespace grenton::runtime
{

// True when a Lua error raised on `state` reaches a handler of that thread.
bool lua_can_unwind(lua_State *state)
{
  return state != nullptr && state->errorJmp != nullptr;
}

} // namespace grenton::runtime
