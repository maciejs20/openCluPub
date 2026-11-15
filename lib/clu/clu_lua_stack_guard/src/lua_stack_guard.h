#pragma once

// C-stack guard of the Lua VM (Z-545, docs/stack-audit.md R5).  The Lua library is built with
// -Dlua_lock(L)=panel_lua_stack_check(L) (llimits.h `#if !defined(lua_lock)`, Lua sources unchanged, D-02), so every
// Lua API entry compares the stack pointer with the start of the guarded stack and raises the Lua error
// "C stack overflow" when less than the reserve is left.  The guarded stack is one address range injected by the host
// (the grenton task, like HostClock); a call whose stack pointer lies outside that range (another task, a native test
// without bounds) is not checked.
// Threads: set_bounds() before the guarded task runs Lua; check() from any thread (state written only while the stack
// pointer lies in the guarded range, i.e. by the guarded task alone).
// Invariant: one raise per overflow – the error path of a raise (deeper than the point of the raise) is not checked,
// otherwise the error message itself would raise again.

#include <cstddef>
#include <cstdint>

struct lua_State;

namespace lua_stack_guard
{

// Host probe: true when a Lua error raised on `L` can unwind to a handler of that thread (a raise without one would
// fall back to the main thread, which may have no handler or belong to another running resume).
using UnwindProbe = bool (*)(lua_State *L);

// Result of one check.
enum class Action : std::uint8_t
{
  None,  // enough stack, outside the guarded range or inside the error path of a raise
  Raise, // raise "C stack overflow"
  Skip,  // below the reserve, but the thread has no handler: no raise, trip state unchanged
};

// Guarded range and the trip state of the decision below.
struct State
{
  std::uintptr_t low = 0;  // lowest address of the guarded stack (0: guard off)
  std::uintptr_t high = 0; // one past the highest address
  std::size_t reserve = 0; // bytes that must stay free below the stack pointer
  bool tripped = false;    // a raise is unwinding
  std::uintptr_t trip_sp = 0; // stack pointer of that raise
};

// Decision for the stack pointer sp: Raise when sp is in [low, high) and less than `reserve` bytes above low, unless a
// raise is unwinding from a shallower frame (sp below trip_sp).  Where Raise would be returned, a non-null `probe` is
// asked about `L` first: false gives Skip without touching the trip state.  Updates the trip state.  Pure.
Action decide(State &state, std::uintptr_t sp, UnwindProbe probe, lua_State *L);

// Sets the probe the lua_lock hook passes to decide(); nullptr = always raise.  Set before the guarded task runs Lua.
void set_unwind_probe(UnwindProbe probe);

// Sets the guarded range [low, high) and the reserve; low == 0 turns the guard off.  Clears the trip state.
void set_bounds(std::uintptr_t low, std::uintptr_t high, std::size_t reserve);

// Number of raises since start (diagnostics and tests).
std::uint32_t raises();

} // namespace lua_stack_guard

// lua_lock hook of the Lua build (panel_lua_stack_check) is declared for C and C++ in this header.
#include "lua_stack_guard_c.h"
