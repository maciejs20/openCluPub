// Loop steps of the static engine (src/grenton/lite/, built only without Lua), called by the grenton task loop through
// grenton/engine.h: the port inputs and values to the executor's module objects, the module-side output timing, the
// executor's pass with the fixed supply reports after a load, the client reports, the counter logs and the engine's
// part of the loop delay.  The GATE identity, the Storage saves and SETTINGS.USR belong to the Lua engine: those steps
// do nothing here.  Grenton task only.

#include "grenton/lite/lite.h"

#include <Arduino.h>

#include "error_log_limit.h"
#include "module_voltage.h"

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/psram.h"
#include "grenton/clu/files/user_storage.h"
#include "task_loop.h"

namespace grenton::internal
{

namespace
{
constexpr const char *kTag = "clu";

// True when the executor takes module inputs (the same rule as the Lua engine's open Vm).
bool delivers()
{
  const LiteState &l = lite();
  return task_loop::should_deliver_port_input(l.open, l.open && l.engine.loaded());
}

// Drains the port-input queue into the DIN objects (the module filter of a pin ran in the ESP32 plugin, MQTT inputs
// have none, A-41); the state given to the object goes to the port snapshot for the MQTT mirror.
void step_drain_port_input()
{
  grenton::PortInputEvent ev;
  while (grenton::take_port_input(ev))
  {
    if (delivers())
    {
      lite().engine.apply_din_input(ev.sn, ev.port_index, ev.value);
      update_din_state(ev.sn, ev.port_index, ev.value);
    }
  }
}

// Drains the value-input queue: every event updates the port's data state; an AnalogIN value or a 1-Wire report
// (identity, loss, reading through the model of its hub, with the board's sensor limit per hub) reaches the executor
// while a project runs.
void step_drain_port_value()
{
  grenton::PortValueEvent ev;
  while (grenton::take_port_value(ev))
  {
    devices::ValueReport report;
    const bool has_report = take_value_report(ev, report);
    if (!delivers() || ev.pause_report)
    {
      continue;
    }
    const bool one_wire = ev.has_ident || ev.lost || (has_report && report.sink == devices::ValueSink::OneWire);
    if (!one_wire)
    {
      // Only ANALOG_DIN ports give an AnalogIn report; without the module type the glue is not built (Z-799).
      if constexpr (board::kModuleTypes.analog_din)
      {
        if (has_report && report.sink == devices::ValueSink::AnalogIn)
        {
          lite().engine.apply_analog(ev.sn, report.number, static_cast<std::uint32_t>(report.scaled));
        }
      }
      continue;
    }
    module_logic::one_wire::Report r;
    r.has_ident = ev.has_ident;
    r.hub_sn = ev.hub_sn;
    r.sensor_sn = ev.sensor_sn;
    r.lost = ev.lost && !ev.has_value;
    r.has_value = has_report && report.sink == devices::ValueSink::OneWire;
    r.hundredths = report.scaled;
    // A sensor whose hub is not known follows the DIGITAL_IN_FM rules (None only on a lock timeout).
    r.hub_kind = sensor_hub_type(ev.sn) == devices::HubType::AnalogDin ? grenton::value_events::HubKind::AnalogDin
                                                                       : grenton::value_events::HubKind::DigitalInFm;
    lite().engine.apply_one_wire(ev.sn, r, board::kLimits.sensors_per_hub);
  }
}

// The fixed supply reports after the first pass of a load: 24.0 V on every PowerSupplyVoltage (A-4) and AnalogIN7 of
// an ANALOG_DIN without a source on it (none on a fixed set without ANALOG_DIN), then every held AnalogIN value again
// (a module keeps measuring across the reload).  The AnalogIN parts only with the ANALOG_DIN module type: no other
// module gives AnalogIn values, so they are not built without it (Z-799).
void report_after_load()
{
  static_engine::Engine &e = lite().engine;
  const auto hundredths = static_cast<std::uint32_t>(grenton::proto::kModuleSupplyVoltage * 100.0 + 0.5);
  e.report_supply(hundredths);
  if constexpr (!board::kModuleTypes.analog_din)
  {
    return;
  }
  std::uint32_t sns[devices::kMaxBusModules] = {};
  const std::size_t count = copy_unbound_supply_inputs(sns, devices::kMaxBusModules, "report_after_load");
  for (std::size_t i = 0; i < count; ++i)
  {
    e.apply_analog(sns[i], devices::kAnalogDinSupplyInput, hundredths);
  }
  psram::Array<devices::HeldValueReport> held;
  const std::size_t n = copy_held_reports(held, "report_after_load");
  for (std::size_t i = 0; i < n; ++i)
  {
    const devices::ValueReport &r = held[i].report;
    if (r.sink == devices::ValueSink::AnalogIn)
    {
      e.apply_analog(held[i].sn, r.number, static_cast<std::uint32_t>(r.scaled));
    }
  }
}

} // namespace

} // namespace grenton::internal

namespace grenton::engine
{

// The port-input queue to the DIN objects, the module-side output deadlines, the value-input queue; no SmartPanel on
// a board without Lua.
void step_port_io(std::uint32_t now, std::uint32_t)
{
  using namespace internal;
  step_drain_port_input();
  if (lite().open)
  {
    lite().engine.poll_outputs(now);
  }
  step_drain_port_value();
}

// No GATE identity without Lua.
void step_gate(std::uint32_t) {}

// The executor's pass (events, OnInit, timer steps caught up from their grid, waiting remote calls) with the clock read
// now (a reload earlier in this loop pass stamped OnInit after the pass's `now`); a catch-up of more than
// cfg::kGrentonCatchupWarnSteps steps is logged once until a catch-up is short again.  Then the fixed supply reports
// after the first pass of a load.
void step(std::uint32_t)
{
  using namespace internal;
  LiteState &l = lite();
  if (!l.open || !internal::runtime().scripts_loaded)
  {
    return;
  }
  static bool s_backlog_logged = false;
  const std::uint32_t steps = l.engine.step(host_now_ms());
  if (steps > cfg::kGrentonCatchupWarnSteps && !s_backlog_logged)
  {
    s_backlog_logged = true;
    LOGW(kTag, "static timer catch-up: %lu steps of 100 ms", static_cast<unsigned long>(steps));
  }
  else if (steps <= cfg::kGrentonCatchupWarnSteps)
  {
    s_backlog_logged = false;
  }
  if (l.engine.take_supply_report())
  {
    report_after_load();
  }
}

// The client reports that changed at the poll ticks of the CLU timer, sent like the Lua engine's
// (proto/udp/client_reports.cpp): batch after batch until one is not full, so every changed report of the tick goes
// out (Z-746); the poll pass ends at the last client, so the loop is bounded by the client table.
void send_client_reports(int fd, std::uint32_t)
{
  using namespace internal;
  Runtime &rt = internal::runtime();
  LiteState &l = lite();
  if (fd < 0 || !l.open || rt.work == nullptr || rt.keys == nullptr)
  {
    return;
  }
  static_engine::ClientReport reports[kLiteReportsPerLoop];
  constexpr int kBatch = static_cast<int>(kLiteReportsPerLoop);
  int count = kBatch;
  while (count == kBatch)
  {
    count = l.engine.poll_clients(reports, kBatch);
    for (int i = 0; i < count; ++i)
    {
      send_client_report(reports[i].ip, reports[i].port, std::string_view(reports[i].text, reports[i].len));
    }
  }
}

// The Storage snapshot after a change (the registered user variables and the boxes, like the Lua engine); the static
// engine keeps no SETTINGS.USR records (A-102).
void step_persist(std::uint32_t now)
{
  internal::step_save_storage_snapshot(now);
}

// One line per pass in which the executor dropped events or lost remote calls, only when the counter rose; event
// bodies ended on a call error (the static engine's runtime script errors) through the per-source log limit of the
// Lua engine's runtime errors (Z-880: one source, the engine keeps no object or text), so a body failing every
// 100 ms gives one line a minute with the total; the dashboard shows the counters (grenton.script).
void step_logs()
{
  using namespace internal;
  const static_engine::Counters &c = lite().engine.counters();
  static std::uint32_t s_dropped = 0;
  static std::uint32_t s_errors = 0;
  static std::uint32_t s_remote = 0;
  static runtime::ErrorLogSource s_error_source[1];
  static runtime::ErrorLogLimit s_error_limit(
      s_error_source, 1, runtime::ErrorLogTiming{cfg::kGrentonLuaErrorLogGapMs, cfg::kGrentonLuaErrorLogRepeatMs});
  if (task_loop::should_log_count_rise(s_dropped, c.events_dropped))
  {
    LOGW(kTag, "static events dropped (total %u)", static_cast<unsigned>(s_dropped));
  }
  const auto now = static_cast<std::uint32_t>(millis());
  const std::uint32_t errors_before = s_errors;
  if (c.action_errors < errors_before)
  {
    s_error_limit.reset();
  }
  bool log_errors = false;
  if (task_loop::should_log_count_rise(s_errors, c.action_errors))
  {
    log_errors = s_error_limit.on_error(0, 0, s_errors - errors_before, now).log;
  }
  std::int32_t source = 0;
  std::uint32_t repeats = 0;
  log_errors = s_error_limit.take_due(now, source, repeats) || log_errors;
  if (log_errors)
  {
    LOGW(kTag, "static event body ended on a call error (total %u)", static_cast<unsigned>(s_errors));
  }
  if (task_loop::should_log_count_rise(s_remote, c.remote_failed))
  {
    LOGW(kTag, "remote call not sent or not answered (total %u)", static_cast<unsigned>(s_remote));
  }
}

// The next DOUT module deadline (Z-501) while the executor is open.
void fill_loop_delay(task_loop::LoopDelayInput &in, std::uint32_t)
{
  const internal::LiteState &l = internal::lite();
  if (l.open)
  {
    in.module_due_left_ms = l.engine.outputs_left_ms(static_cast<std::uint32_t>(millis()));
  }
}

// No engine sockets without the GATE identity.
void add_wait_fds(fd_set &, int &) {}

} // namespace grenton::engine
