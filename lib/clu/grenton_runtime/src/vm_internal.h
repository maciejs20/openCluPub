#pragma once

// Purpose: private records of the Vm shared by its source files (script_load.cpp, event_queue.cpp,
// script_jobs.cpp, script_files.cpp, host_step.cpp): the callback list of one object, one entry of the event queue,
// the hook period, the registry lookup of the Vm and the protected call helper.  Not an API
// for plugins or the firmware (that is req_eval.h and class_catalog.h).  Grenton task only.

#include "class_catalog.h"
#include "clu_env.h"
#include "lua.hpp"

#include <cstddef>
#include <cstdint>

namespace grenton::runtime
{

// Callbacks of one object, laid out like the CLU item (dump:271466): 16 event vectors, each with a lazily
// allocated array of six registry references (P-15).  The list and the arrays come from the per-object allocator
// (allocate_object_block: PSRAM first on the board), zeroed like the CLU's _mem_alloc_zero.  No std::atomic here.
struct EventList
{
  int *refs[clu_env::kEventVectors] = {};
  std::uint8_t n[clu_env::kEventVectors] = {};
};

// One entry of the event queue (struct lua_cmd_system_event of the CLU): an object event (handler == nullptr: the
// internal observers and the Lua handlers of `event` on `slot`) or a call of an internal handler with `ctx`.
struct QueuedEvent
{
  InternalHandler handler = nullptr;
  void *ctx = nullptr;
  EventArgs args{};
  std::int16_t slot = -1;
  std::uint8_t event = 0;
};

class Vm;

// Context of a tick host step: the tick to run.
struct TickStep
{
  TickFn fn = nullptr;
};

// Context of a client report host step: the client's list reference and id in, the report_of result out.
struct ReportStep
{
  Vm *vm = nullptr;
  int list_ref = 0;
  std::uint32_t id = 0;
  bool ok = false;
};

// Context of a protected script load: the file (and for the emergency script the built-in text) in, the load status
// out; the chunk or the error message is left on the stack.
struct LoadStep
{
  Vm *vm = nullptr;
  const char *file = nullptr;
  const char *fallback = nullptr;
  std::size_t fallback_n = 0;
  int status = 0;
};

// Registry key under which the state keeps a pointer back to its Vm.
inline constexpr const char *kVmRegistryKey = "clu.vm";

class Vm;

// The Vm stored in the Lua registry of `state` (under kVmRegistryKey); nullptr when absent.  Leaves the stack as it
// was.
inline Vm *vm_of(lua_State *state)
{
  lua_getfield(state, LUA_REGISTRYINDEX, kVmRegistryKey);
  auto *vm = static_cast<Vm *>(lua_touserdata(state, -1));
  lua_pop(state, 1);
  return vm;
}

// The time hook runs every this many instructions (feed, pace, deadline checks).
inline constexpr int kHookInstructions = 1000;

// Runs `fn(ctx)` under lua_pcall on `state` (only a light C function and a light userdata are pushed, so the call
// itself does not allocate before it is protected), leaving `nresults` results on success.  False when the stack had
// no room or `fn` raised an error; the error text is copied into `err` (when given) before it is popped.
bool protected_call(lua_State *state, lua_CFunction fn, void *ctx, int nresults = 0, char *err = nullptr,
                    std::size_t err_cap = 0);

} // namespace grenton::runtime
