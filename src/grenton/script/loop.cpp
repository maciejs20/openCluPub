// Loop steps of the Lua engine (src/grenton/script/, built only with Lua), called by the grenton task loop through
// grenton/engine.h: the module objects (modules/module_io.cpp, not in a gatealarm image), the GATE Modbus
// objects, the Vm pass with the SmartPanel page, the client reports, the saves of the object state, the counter logs
// and the engine's part of the loop delay and wait set.  Grenton task only.

#include "grenton/script/script.h"

#include <Arduino.h>
#include <esp_heap_caps.h>

#include <cstring>
#include <string_view>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/heap_timing.h"
#include "core/log.h"
#include "core/psram.h"
#include "grenton/clu/files/user_storage.h"
#include "grenton/script/smartpanel/panel_hooks.h"
#include "task_loop.h"

namespace grenton::internal
{

namespace
{
constexpr const char *kTag = "clu";

// Advances the Lua VM, polls jobs, and flushes finished req: replies.  The timer catch-up reads the clock
// itself: a reload earlier in this loop pass stamped the timers after the pass's `now`.  A catch-up of more
// than cfg::kGrentonCatchupWarnSteps steps is logged once until a catch-up is short again.
void step_advance_lua(std::uint32_t now)
{
  const Runtime &rt = runtime();
  ScriptState &s = script();
  if (task_loop::should_advance_lua(s.lua != nullptr, rt.scripts_loaded))
  {
    static bool s_backlog_logged = false;
    const std::uint32_t steps = s.lua->advance(host_now_ms(), feed_lua_load);
    if (steps > cfg::kGrentonCatchupWarnSteps && !s_backlog_logged)
    {
      s_backlog_logged = true;
      LOGW(kTag, "lua timer catch-up: %lu steps of 100 ms", static_cast<unsigned long>(steps));
    }
    else if (steps <= cfg::kGrentonCatchupWarnSteps)
    {
      s_backlog_logged = false;
    }
    s.lua->poll_jobs(now);
    flush_finished_reqs();
    if (s.lua->main_ended())
    {
      // Lua_Execute of main.lua returned (its loop ended or raised an error): Lua_Task goes on like after a failed
      // start, with the time since the start for the bad main.lua rule.
      const CpuBoostGuard boost;
      after_start_failed(*s.lua, static_cast<std::uint32_t>(millis()) - s.main_started_ms);
      note_emergency_state(static_cast<std::uint32_t>(millis()));
      publish_status();
      return;
    }
    if (s.supply_report_pending)
    {
      // After the first Lua pass (SYSTEM.Init, OnInit): the module STATUS is postponed until Lua runs.
      s.supply_report_pending = false;
      if constexpr (kModuleObjects)
      {
        report_fixed_supply(s.lua->state());
        // A bound AnalogIN keeps its source value across the reload (the source reports only on change).
        report_held_values(s.lua->state());
      }
    }
  }
}

// Logs the first Lua heap refusal of each kind: the limit reached, or PSRAM without a block while the limit allowed
// the growth (with the free PSRAM and its largest block, Z-187; the internal heap on a board without PSRAM).
void step_log_lua_heap_denied()
{
  const ScriptState &s = script();
  if (s.lua_budget != nullptr)
  {
    static std::uint32_t lua_denied_seen = 0;
    static std::uint32_t lua_failed_seen = 0;
    if (task_loop::should_log_lua_heap_denied(lua_denied_seen, s.lua_budget->denied()))
    {
      LOGW(kTag, "lua heap limit reached (%u B)", static_cast<unsigned>(s.lua_budget->limit()));
    }
    if (task_loop::should_log_lua_heap_denied(lua_failed_seen, s.lua_budget->failed()))
    {
      // The memory the blocks come from (decided at compile time from the board placement): PSRAM, or the internal
      // heap on a board without PSRAM, where psram::stats() is all zeros.
      std::size_t free_b = 0;
      std::size_t largest = 0;
      const char *kind = "PSRAM";
      if constexpr (board::kPlacement.psram_first)
      {
        const psram::Stats st = psram::stats();
        free_b = st.free;
        largest = st.largest;
      }
      else
      {
        static heap_timing::Site s_site{"lua denied largest"};
        kind = "internal";
        free_b = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        largest = heap_timing::largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, s_site);
      }
      LOGE(kTag, "lua %s allocation failed at %u B used: %s free %u B, largest block %u B", kind,
           static_cast<unsigned>(s.lua_budget->used()), kind, static_cast<unsigned>(free_b),
           static_cast<unsigned>(largest));
    }
  }
}

// Logs one line per loop pass in which event coroutines were aborted by the slice limit (D-10); the
// dashboard shows the counter through publish_status().
void step_log_lua_slice_timeouts()
{
  const ScriptState &s = script();
  static std::uint32_t s_seen = 0;
  if (s.lua != nullptr && task_loop::should_log_count_rise(s_seen, s.lua->slice_timeouts()))
  {
    LOGW(kTag, "lua coroutine aborted after %u ms without yield (total %u): %s",
         static_cast<unsigned>(cfg::kGrentonLuaSliceMs), static_cast<unsigned>(s_seen), s.lua->last_slice_timeout());
  }
}

// Logs one line per loop pass in which openClu host steps (object tick, client report, internal event) ended with a
// Lua error, only when the counter rose; the dashboard shows the counter through publish_status().
void step_log_lua_host_errors()
{
  const ScriptState &s = script();
  static std::uint32_t s_seen = 0;
  if (s.lua != nullptr && task_loop::should_log_count_rise(s_seen, s.lua->host_step_errors()))
  {
    LOGW(kTag, "lua host step failed (total %u): %s", static_cast<unsigned>(s_seen), s.lua->last_host_step_error());
  }
}

} // namespace

} // namespace grenton::internal

namespace grenton::engine
{

// The port-input queue to the DIN objects, the module-side output timing, the value-input queue to the value objects,
// then the SmartPanel input of the module `module_sn` (to the PANEL objects of the open Vm, dropped without one).
void step_port_io(std::uint32_t now, std::uint32_t module_sn)
{
  using namespace internal;
  if constexpr (kModuleObjects)
  {
    step_module_io();
  }
  if constexpr (board::kFeatures.smartpanel)
  {
    const ScriptState &s = script();
    const bool open = s.lua != nullptr && s.lua->opened();
    panel_hooks::drain_input(open ? s.lua->state() : nullptr, now, module_sn);
  }
}

// GATE mode: one step of the Modbus objects and their TCP sockets (result of the transaction in flight, then the next
// one) before Lua runs, so a waiting ReadValue / WriteValue resumes in the same pass; without scripts the Modbus TCP
// sockets are closed.  In the gatealarm image one step of the GATE ALARM runtime.  Nothing in CLU mode.
void step_gate(std::uint32_t now)
{
  if constexpr (kGateAlarm)
  {
    // GATE ALARM: the beWave mapper takes the hub messages and posts the commands before Lua reads the values.
    // The page lists the Jablotron objects of a loaded script (none without one).
    const internal::ScriptState &s = internal::script();
    const bool loaded = s.lua != nullptr && s.lua->opened() && internal::runtime().scripts_loaded;
    internal::gate_alarm_step(loaded ? s.lua->state() : nullptr, now);
  }
  if constexpr (kGateAvailable)
  {
    using namespace internal;
    const Runtime &rt = internal::runtime();
    const ScriptState &s = script();
    if (!gate_mode())
    {
      return;
    }
    if (s.lua != nullptr && s.lua->opened() && rt.scripts_loaded)
    {
      gate_modbus_step(s.lua->state(), now);
    }
    else
    {
      gate_modbus_tcp_close_all();
    }
  }
}

// Ticks the SmartPanel timers (hint, FreeDraw timeout, cleaning mode), mirrors the LCD state into the PANEL objects,
// advances Lua, runs the thermostat page and refreshes the SmartPanel snapshot.  Grenton task, every loop pass.
void step(std::uint32_t now)
{
  using namespace internal;
  const ScriptState &s = script();
  if constexpr (board::kFeatures.smartpanel)
  {
    // The LCD state is read only while Lua is open, as before the hooks.
    const bool open = s.lua != nullptr && s.lua->opened();
    panel_hooks::tick(open ? s.lua->state() : nullptr, now, open && lcd_is_on());
  }
  step_advance_lua(now);
  if (s.lua == nullptr || !s.lua->opened())
  {
    return;
  }
  if constexpr (board::kFeatures.smartpanel)
  {
    panel_hooks::after_lua(*s.lua, now, lcd_is_on());
  }
}


// Sends the due client reports of the Lua VM (registered UDP clients) through the generic report send
// (proto/udp/client_reports.cpp): batch after batch until one is not full, so every changed report of the tick goes
// out (Z-746); the poll pass ends at the last client, so the loop is bounded by the client table.  Grenton task only.
void send_client_reports(int fd, std::uint32_t)
{
  using namespace internal;
  Runtime &rt = internal::runtime();
  const ScriptState &s = script();
  if (fd < 0 || s.lua == nullptr || rt.work == nullptr || rt.keys == nullptr)
  {
    return;
  }
  constexpr int kBatch = static_cast<int>(kClientReportsPerLoop);
  int count = kBatch;
  while (count == kBatch)
  {
    count = s.lua->poll_clients(s.block->reports, kBatch);
    for (int i = 0; i < count; ++i)
    {
      const runtime::Vm::ClientReport &report = s.block->reports[i];
      send_client_report(report.ip, report.port, std::string_view(report.text, report.len));
    }
  }
}


// The Storage snapshot after a change, then one flush try of a:\SETTINGS.USR when due.
void step_persist(std::uint32_t now)
{
  internal::step_save_storage_snapshot(now);
  internal::step_flush_object_settings(now);
}

// The Lua heap refusals, aborted slices and failed host steps (one line per rise), the runtime Lua errors of handlers
// (per-source limit, Z-880), then the FreeDraw overflow of the SmartPanel.
void step_logs()
{
  using namespace internal;
  step_log_lua_heap_denied();
  step_log_lua_slice_timeouts();
  step_log_lua_host_errors();
  step_log_lua_errors();
  if constexpr (board::kFeatures.smartpanel)
  {
    panel_hooks::log_freedraw_overflow();
  }
}

// While the Vm is open: the next DOUT deadline (Z-501), at most cfg::kAoutRampPassMs while an AnalogOUT ramps (I-15)
// and, in GATE mode, the next ModbusRTU poll or transaction step.
void fill_loop_delay(task_loop::LoopDelayInput &in, std::uint32_t now)
{
  using namespace internal;
  const ScriptState &s = script();
  if (s.lua == nullptr || !s.lua->opened())
  {
    return;
  }
  if constexpr (kModuleObjects)
  {
    in.module_due_left_ms = module_outputs_left_ms(s.lua->state(), static_cast<std::uint32_t>(millis()));
    if (module_aout_ramping() && in.module_due_left_ms > cfg::kAoutRampPassMs)
    {
      in.module_due_left_ms = cfg::kAoutRampPassMs;
      in.module_due_source = task_loop::ModuleDueSource::AoutRamp;
    }
  }
  if constexpr (kGateAvailable)
  {
    // GATE ModbusRTU objects: a due poll or a transaction in flight shortens the sleep.
    if (gate_mode())
    {
      const std::uint32_t gate_left = gate_modbus_due_left_ms(now);
      if (gate_left < in.module_due_left_ms)
      {
        in.module_due_left_ms = gate_left;
        in.module_due_source = task_loop::ModuleDueSource::GateModbus;
      }
    }
  }
}

// GATE Modbus TCP sockets in GATE mode: a request to a ModbusServer object or a ModbusClient answer wakes the loop.
void add_wait_fds(fd_set &set, int &max_fd)
{
  if constexpr (kGateAvailable)
  {
    if (gate_mode())
    {
      internal::gate_modbus_tcp_add_wait_fds(set, max_fd);
    }
  }
}

} // namespace grenton::engine
