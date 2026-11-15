// The Lua engine's fields of the status snapshot (src/grenton/script/, built only with Lua; engine::fill_status, called
// last by publish_status()): the Vm counters (events, slices, host steps, client reports), the object limits and the
// board limit use, the Lua heap budget, the module object and Thermostat warnings, the port 24 console, the SmartPanel
// fields, the "Wait skrócone" suffix of the Lua text and the project engine report.  Grenton task only.

#include "grenton/script/script.h"

#include <algorithm>
#include <cstdio>

#include "io_din8/io_din8.h"
#include "lua_report.h"
#include "thermostat/thermostat.h"
#include "value_io/value_io.h"

#include "bsp/board.h"
#include "grenton/proto/telnet/telnet_shell_server.h"
#include "grenton/script/smartpanel/panel_hooks.h"

namespace grenton::internal
{

namespace
{

// Script counters of the snapshot: events without a coroutine, event runs stopped by the pass bound, aborted slices,
// failed host steps, MQTT client reports kept back (no cloud, A-21), client reports refused by the Vm (added to the
// frame refusals of the module) and the Thermostat warning (a thermostat without its hidden Scheduler).
void fill_script_counters(const runtime::Vm *vm, Snapshot &next)
{
  const std::uint32_t dropped = vm != nullptr ? static_cast<std::uint32_t>(vm->dropped_events()) : 0;
  next.events_dropped = task_loop::saturate_count16(dropped);
  next.event_pass_limits = vm != nullptr ? vm->event_pass_limits() : 0;
  const int no_memory = vm != nullptr ? vm->events_no_memory() : 0;
  next.events_no_memory = static_cast<std::uint8_t>(no_memory < 0xFF ? no_memory : 0xFF);
  next.lua_slice_timeouts = vm != nullptr ? vm->slice_timeouts() : 0;
  next.lua_host_errors = vm != nullptr ? vm->host_step_errors() : 0;
  next.client_reports_cloud = vm != nullptr ? vm->client_reports_cloud() : 0;
  next.client_reports_dropped += vm != nullptr ? vm->client_reports_too_long() : 0;
  next.therm_no_scheduler = clu_objects::thermostat::scheduler_missing();
  // Object state allocation failures of io_din8 / value_io (MD-1).
  next.object_alloc_failed = modules_objects::io_din8::io_alloc_failed() || modules_objects::value_io::alloc_failed();
}

// Port 24 state of the snapshot.
void fill_shell_state(Snapshot &next)
{
  const TelnetShellState shell = telnet_shell_state();
  next.telnet_shell_listen = shell.listening;
  next.telnet_shell_client = shell.client;
  next.telnet_shell_credentials = shell.credentials;
}

// Lua limits of the snapshot: objects refused by a full class pool or by the board's object slots (the first one with
// the limit, grenton.limit_overflow), the board limit counters and the Lua heap budget.
void fill_lua_limits(const ScriptState &s, Snapshot &next)
{
  const int pool_full = s.lua != nullptr ? s.lua->pool_full() : 0;
  next.pool_full = static_cast<std::uint8_t>(pool_full < 0xFF ? pool_full : 0xFF);
  if (s.lua != nullptr)
  {
    const runtime::Vm::SlotOverflow &over = s.lua->slot_overflow();
    next.slot_overflow_count = static_cast<std::uint16_t>(std::min(over.count, 0xFFFF));
    next.slot_overflow_max = static_cast<std::uint16_t>(over.max);
    std::snprintf(next.slot_overflow_name, sizeof next.slot_overflow_name, "%s", over.name);
  }
  note_vm_usage(s.lua);
  if (s.lua_budget != nullptr)
  {
    next.lua_heap_used = static_cast<std::uint32_t>(s.lua_budget->used());
    next.lua_heap_peak = static_cast<std::uint32_t>(s.lua_budget->peak());
    next.lua_heap_limit = static_cast<std::uint32_t>(s.lua_budget->limit());
    next.lua_heap_denied = s.lua_budget->denied();
    next.lua_heap_failed = s.lua_budget->failed();
  }
}

// Publishes the Lua state in the project engine report (the httpd task reads the copy, never the Vm).  The snapshot's
// own lua_loaded and lua_emergency feed it, so both reports agree; the counts only the static engine has stay 0.
void publish_lua_report(const ScriptState &s, const Snapshot &next)
{
  runtime::lua_report::Input in;
  in.files_ok = runtime().files_ok;
  in.loaded = next.lua_loaded;
  in.emergency = next.lua_emergency != EmergencyCause::None;
  in.read_error = next.lua_emergency == EmergencyCause::ReadError;
  in.gate_float = next.lua_emergency == EmergencyCause::GateModbusFloat;
  in.interpreter_failed = s.interpreter_failed;
  in.emergency_failed = s.emergency_failed;
  in.vm_open = s.lua != nullptr && s.lua->opened();
  in.vm_ready = in.vm_open && s.lua->ready();
  in.vm_objects = in.vm_open ? s.lua->object_count() : 0;
  const runtime::lua_report::State state = runtime::lua_report::map(in);
  ScriptReport r;
  r.engine = "lua";
  r.loaded = state.loaded;
  r.emergency = state.emergency;
  r.ready = state.ready;
  r.load_error = state.load_error;
  r.objects = state.objects;
  r.objects_max = board::kLimits.object_slots;
  publish_script_report(r, 0, nullptr, nullptr);
}

} // namespace

// The object slots and coroutine jobs of the Vm with their peaks to the board limit use; kept without a Vm.
void note_vm_usage(const runtime::Vm *vm)
{
  if (vm == nullptr)
  {
    return;
  }
  note_script_usage(static_cast<std::size_t>(vm->object_count()), static_cast<std::size_t>(vm->object_peak()),
                    static_cast<std::size_t>(vm->jobs_used()), static_cast<std::size_t>(vm->jobs_peak()));
}

} // namespace grenton::internal

namespace grenton::engine
{

// Every engine field of `next`; the Lua text (already in next.lua) gets the suffix while a Wait was shortened; the
// project engine report is published with it.
void fill_status(Snapshot &next)
{
  using namespace internal;
  const ScriptState &s = script();
  fill_script_counters(s.lua, next);
  fill_shell_state(next);
  fill_lua_limits(s, next);
  // a:\SETTINGS.USR restore or write failure (Z-864, audit A3-04).
  next.object_settings_failed = object_settings_failed();
  if constexpr (board::kFeatures.smartpanel)
  {
    panel_hooks::build_snapshot(next);
  }
  if (s.lua != nullptr && s.lua->wait_shortened())
  {
    // 31 bytes of the load text + the 16-byte suffix fill the 48-byte field; the load texts are at most 30 bytes.
    char lua_buf[sizeof next.lua];
    std::snprintf(lua_buf, sizeof lua_buf, "%.31s; Wait skrócone", next.lua);
    std::snprintf(next.lua, sizeof next.lua, "%.*s", static_cast<int>(sizeof next.lua) - 1, lua_buf);
  }
  publish_lua_report(s, next);
}

} // namespace grenton::engine
