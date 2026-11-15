// C-stack guard of the Lua VM (Z-545): the decision, the injected bounds and the lua_lock hook of the Lua build.

#include "lua_stack_guard.h"

#include <atomic>

// Declared here instead of including lauxlib.h: the Lua library depends on this one (it force-includes
// lua_stack_guard_c.h), so this library does not depend back on Lua; the definition is lauxlib.c of Lua 5.3.6.
extern "C" int luaL_error(lua_State *L, const char *fmt, ...);

namespace lua_stack_guard
{
namespace
{
// Guarded range and trip state.  Written by set_bounds() before the guarded task runs Lua and by check() only while
// the stack pointer lies in the guarded range (the guarded task alone); other threads only read low/high and leave.
State s_state;
// Raise count; atomic because the web page may read it from another task (load/increment only, no CAS).
std::atomic<std::uint32_t> s_raises{0};
// Unwind probe of the host (nullptr = always raise); load/store only.
std::atomic<UnwindProbe> s_probe{nullptr};
} // namespace

// Decision for one stack pointer (see header).
Action decide(State &state, std::uintptr_t sp, UnwindProbe probe, lua_State *L)
{
  if (state.low == 0 || sp < state.low || sp >= state.high)
  {
    return Action::None;
  }
  if (sp - state.low >= state.reserve)
  {
    state.tripped = false;
    return Action::None;
  }
  // Frames of the raise's own error path (message formatting, lua_error) lie below the point of the raise.
  if (state.tripped && sp < state.trip_sp)
  {
    return Action::None;
  }
  // A raise on a thread without a handler would longjmp through the main thread (panic or another resume).
  if (probe != nullptr && !probe(L))
  {
    return Action::Skip;
  }
  state.tripped = true;
  state.trip_sp = sp;
  return Action::Raise;
}

// Sets the unwind probe (see header).
void set_unwind_probe(UnwindProbe probe)
{
  s_probe.store(probe, std::memory_order_relaxed);
}

// Sets the guarded range and clears the trip state (see header).
void set_bounds(std::uintptr_t low, std::uintptr_t high, std::size_t reserve)
{
  s_state = State{};
  s_state.reserve = reserve;
  s_state.high = high;
  s_state.low = low;
}

// Raise count (see header).
std::uint32_t raises()
{
  return s_raises.load(std::memory_order_relaxed);
}

} // namespace lua_stack_guard

// lua_lock hook: O(1) compare of the frame address with the guarded range; on Raise a Lua error unwinds to the
// nearest protected call (luaL_error does not return); on Skip the thread has no handler and the call goes on.
extern "C" void panel_lua_stack_check(struct lua_State *L)
{
  const auto sp = reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0));
  const lua_stack_guard::UnwindProbe probe = lua_stack_guard::s_probe.load(std::memory_order_relaxed);
  if (lua_stack_guard::decide(lua_stack_guard::s_state, sp, probe, L) == lua_stack_guard::Action::Raise)
  {
    lua_stack_guard::s_raises.fetch_add(1, std::memory_order_relaxed);
    luaL_error(L, "C stack overflow");
  }
}
