// Purpose: protected host steps of the Vm – Lua work the panel starts on the main thread outside a script job
// (object ticks, client reports, internal event handlers and observers, the script loads).  Each runs under
// lua_pcall, so a Lua error or an out-of-memory error skips the step instead of reaching the Lua panic handler;
// the ticks, reports and event steps also run under the time hook and the slice deadline (a looping `get` is
// aborted).  Grenton task only.

#include "req_eval.h"

#include "vm_internal.h"

#include <cstdio>

namespace grenton::runtime
{

// Runs one host step (see the header): sets the time hook on state_, arms the slice deadline, calls `fn(ctx)` under
// lua_pcall, disarms and restores the previous hook.  An error is counted with its text.
bool Vm::host_step(lua_CFunction fn, void *ctx)
{
  lua_State *const state = state_;
  if (state == nullptr)
  {
    return false;
  }
  const lua_Hook old_hook = lua_gethook(state);
  const int old_mask = lua_gethookmask(state);
  const int old_count = lua_gethookcount(state);
  lua_sethook(state, &Vm::time_hook, LUA_MASKCOUNT, kHookInstructions);
  // arm_slice restarts the pace period; a host step is part of the caller's pass (e.g. a timer catch-up in advance),
  // so the period running before the step is kept.
  const std::uint32_t pace_last = pace_last_;
  const bool armed = arm_slice();
  pace_last_ = pace_last;
  char err[sizeof host_step_detail_] = {};
  const bool ok = protected_call(state, fn, ctx, 0, err, sizeof err);
  end_slice(armed, nullptr, LUA_OK, false);
  lua_sethook(state, old_hook, old_mask, old_count);
  if (!ok)
  {
    host_step_errors_ += 1;
    std::snprintf(host_step_detail_, sizeof host_step_detail_, "%s", err);
  }
  return ok;
}

// Runs every registered tick once, each as its own protected host step: a Lua error skips that tick only.
void Vm::run_tick_steps()
{
  for (int t = 0; state_ != nullptr && t < tick_count(); ++t)
  {
    TickStep tick;
    tick.fn = tick_at(t);
    host_step(&Vm::tick_step, &tick);
  }
}

// Number of failed host steps since open().
std::uint32_t Vm::host_step_errors() const
{
  return host_step_errors_;
}

// Lua text of the last failed host step, "" before the first.
const char *Vm::last_host_step_error() const
{
  return host_step_detail_;
}

// Host step body: one registered tick (argument 1 = TickStep); the tick sees an empty stack as before.
int Vm::tick_step(lua_State *state)
{
  const auto *ctx = static_cast<const TickStep *>(lua_touserdata(state, 1));
  lua_settop(state, 0);
  ctx->fn(state);
  return 0;
}

// Host step body: the report of one client (argument 1 = ReportStep); the result of report_of goes to ctx->ok.
int Vm::report_step(lua_State *state)
{
  auto *ctx = static_cast<ReportStep *>(lua_touserdata(state, 1));
  lua_settop(state, 0);
  lua_rawgeti(state, LUA_REGISTRYINDEX, ctx->list_ref);
  ctx->ok = ctx->vm->report_of(state, lua_gettop(state), ctx->id);
  return 0;
}

// Host step body: an internal handler entry of the event queue (argument 1 = QueuedEvent).
int Vm::internal_event_step(lua_State *state)
{
  const auto *entry = static_cast<const QueuedEvent *>(lua_touserdata(state, 1));
  lua_settop(state, 0);
  entry->handler(state, entry->ctx, entry->args);
  return 0;
}

// Host step body: the internal observers of an object event (argument 1 = QueuedEvent).
int Vm::observers_step(lua_State *state)
{
  const auto *entry = static_cast<const QueuedEvent *>(lua_touserdata(state, 1));
  lua_settop(state, 0);
  notify_event_observers(state, entry->slot, entry->event, entry->args);
  return 0;
}

// Protected load body of main.lua (argument 1 = LoadStep): leaves the chunk or the error message as its one result.
int Vm::load_main_step(lua_State *state)
{
  auto *ctx = static_cast<LoadStep *>(lua_touserdata(state, 1));
  lua_settop(state, 0);
  ctx->status = ctx->vm->load_clu_file(state, ctx->file, nullptr);
  return 1;
}

// Protected load body of the emergency script (argument 1 = LoadStep): the file through the hooks, else the built-in
// text, both with the chunk name "@<file>"; leaves the chunk or the error message as its one result.
int Vm::load_emergency_step(lua_State *state)
{
  auto *ctx = static_cast<LoadStep *>(lua_touserdata(state, 1));
  lua_settop(state, 0);
  ctx->status = ctx->vm->load_clu_file(state, ctx->file, nullptr);
  if (ctx->status == LUA_ERRFILE)
  {
    lua_settop(state, 0);
    lua_pushfstring(state, "@%s", ctx->file != nullptr ? ctx->file : "");
    ctx->status = luaL_loadbufferx(state, ctx->fallback != nullptr ? ctx->fallback : "", ctx->fallback_n,
                                   lua_tostring(state, -1), nullptr);
    lua_remove(state, -2);
  }
  return 1;
}

// Runs a protected load (see the header).
int Vm::protected_load(lua_CFunction fn, LoadStep &step)
{
  step.vm = this;
  step.status = LUA_ERRMEM;
  if (!protected_call(state_, fn, &step, 1))
  {
    std::snprintf(load_error_, sizeof load_error_, "%s", "not enough memory");
    return LUA_ERRMEM;
  }
  return step.status;
}

} // namespace grenton::runtime
