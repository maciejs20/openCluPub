// Reader of the CLU emulation area of the fault pass (diag/fault_read.h): the held Grenton snapshot, the project
// engine report, the Lua error report, the value ports and the module flags into CluInputs (the plugin inputs are
// read by fault_read_bus.cpp). App loop only.

#include "diag/fault_read.h"

#include <cstring>

#include "app/app_config.h"
#include "bsp/board.h"

namespace faults
{

namespace
{

// The emergency cause of the snapshot as the evaluator's enum.
CluEmergency emergency_of(grenton::EmergencyCause e)
{
  switch (e)
  {
  case grenton::EmergencyCause::LoadError:
  case grenton::EmergencyCause::NoProject:
    return CluEmergency::LoadError;
  case grenton::EmergencyCause::GateModbusFloat:
    return CluEmergency::GateFloat;
  case grenton::EmergencyCause::ReadError:
    return CluEmergency::ReadError;
  case grenton::EmergencyCause::None:
    break;
  }
  return CluEmergency::None;
}

// The ready issue of /health/ready from the project engine report.
void read_project(CluInputs &c, const grenton::Snapshot &g)
{
  grenton::ScriptReport report;
  grenton::copy_script_report(report);
  const bool load_failed = std::strcmp(report.load_error, "none") != 0;
  grenton::task_loop::ReadyInput r;
  r.enabled = g.enabled;
  r.running = g.running;
  r.emergency = g.lua_emergency != grenton::EmergencyCause::None;
  r.loaded = g.lua_loaded;
  r.load_failed = load_failed;
  r.project_key_set = g.project_key_set;
  r.udp = g.udp;
  r.key_store_failed = g.key_store_failed;
  r.awaiting_project =
      grenton::task_loop::awaiting_project(g.lua_emergency == grenton::EmergencyCause::NoProject, g.project_key_set);
  c.awaiting_project = r.awaiting_project;
  c.issue = grenton::task_loop::ready_issue(r);
  c.emergency_read_error = g.lua_emergency == grenton::EmergencyCause::ReadError;
  c.lua_loaded = g.lua_loaded;
  c.emergency = emergency_of(g.lua_emergency);
  c.lua_stubs = g.lua_stubs;
  c.lua_missing_modules = g.lua_missing_modules;
}

// Setup, module list, listening ports and the port 24 shell.
void read_setup(CluInputs &c, const grenton::Snapshot &g)
{
  c.running = g.running;
  c.workspace = g.workspace;
  c.factory = g.factory;
  c.enabled = g.enabled;
  c.key_derived = g.key_derived;
  c.project_key_set = g.project_key_set;
  c.key_store_failed = g.key_store_failed;
  c.devices = g.devices;
  c.devices_file_rejected = g.devices_file_rejected;
  c.devices_file_read_error = g.devices_file_read_error;
  c.sensors_dropped = g.sensors_dropped > 0;
  c.bindings_dropped = g.bindings_dropped > 0;
  c.outputs_refresh_skipped = g.outputs_refresh_skipped;
  c.object_alloc_failed = g.object_alloc_failed;
  c.overflow_name = g.slot_overflow_count > 0 ? g.slot_overflow_name : nullptr;
  c.udp = g.udp;
  c.tftp_listen = g.tftp_listen;
  c.tcp_listen = g.tcp_listen;
  c.shell_listen = g.telnet_shell_listen;
  c.shell_client = g.telnet_shell_client;
}

// Run time counters of the snapshot.
void read_run(CluInputs &c, const grenton::Snapshot &g)
{
  c.events_dropped = g.events_dropped > 0;
  c.event_loop = g.event_pass_limits > 0;
  c.event_no_memory = g.events_no_memory > 0;
  c.script_timeout = g.lua_slice_timeouts > 0;
  c.lua_host_error = g.lua_host_errors > 0;
  c.lua_no_memory = g.lua_heap_denied > 0;
  c.lua_no_psram = g.lua_heap_failed > 0;
  c.telnet_dropped = g.telnet_dropped > 0;
  c.file_no_memory = g.file_buffer_no_memory > 0;
  c.frame_no_memory = g.frame_no_memory > 0;
  c.call_rejected = g.lua_req[0] != '\0';
  c.pool_full = g.pool_full > 0;
  c.freedraw_overflow = g.freedraw_overflow;
  c.client_report_dropped = g.client_reports_dropped > 0;
  c.therm_no_scheduler = g.therm_no_scheduler;
  c.storage_load_failed = g.storage_load_failed;
  c.storage_save_failed = g.storage_save_failed;
  c.object_settings_failed = g.object_settings_failed;
  // A few dropped frames are normal while OM re-keys the CLU during a discovery (7 seen 2026-12-02, Z-1002): only a
  // running burst of cfg::kCluDroppedFramesFault frames is a fault; it ends when a frame is handled again.
  c.frames_rejected = g.frames_dropped_burst >= cfg::kCluDroppedFramesFault;
  c.replies_lost = g.req_queue_full > 0;
}

// SmartPanel counters, frames, address and ports of the snapshot.
void read_ports(CluInputs &c, const grenton::Snapshot &g)
{
  c.sp_touch_lost = g.smartpanel_input_dropped > 0;
  c.sp_key_no_script = g.smartpanel_key_undelivered > 0;
  c.sp_key_errors = g.smartpanel_key_handler_errors > 0;
  c.sp_remote_failed = g.smartpanel_key_remote_failed > 0;
  c.sp_therm_ids_refused = g.smartpanel_therm_ids_refused > 0;
  c.sp_therm_queue_full = g.smartpanel_therm_req_dropped > 0;
  c.remote_too_long = g.remote_too_long > 0;
  c.tcp_dropped = g.tcp_dropped > 0;
  c.udp_send_failed = g.udp_send_failed > 0;
  c.ip_mismatch = g.ip_mismatch;
  c.om_ip_result = g.om_ip_result;
  c.ip_mismatch_reason = g.ip_mismatch_reason;
  c.port_input_overflow = g.port_input_overflow > 0;
  c.port_updates_lost = g.port_updates_lost > 0;
}

// Reads guarded by a lock wait (the last value is kept when the wait runs out), names, module flags.
void read_guarded(CluInputs &c, ReadHold &hold)
{
  std::size_t count = 0;
  std::size_t total = 0;
  if (grenton::copy_value_port_issues(nullptr, 0, count, total))
  {
    hold.value_ports_no_data = total > 0;
  }
  c.value_ports_no_data = hold.value_ports_no_data;
  if constexpr (board::kFeatures.lua)
  {
    // About 190 bytes on the app loop stack, only for this call.
    grenton::LuaErrorReport r;
    if (grenton::copy_lua_errors(r))
    {
      hold.lua_error = r.count > 0;
    }
    c.lua_error = hold.lua_error;
  }
  std::uint16_t named = 0;
  std::uint16_t name_issues = 0;
  grenton::element_names_stats(named, name_issues);
  c.tree_names = name_issues > 0;
  c.port_queue_no_memory = grenton::port_queue_no_memory();
  if constexpr (board::kFeatures.smartpanel)
  {
    c.sp_therm_no_memory = grenton::smartpanel_therm_no_memory();
  }
}

} // namespace

// See diag/fault_read.h.
void read_clu(Inputs &in, const grenton::Snapshot &g, ReadHold &hold)
{
  CluInputs &c = in.clu;
  c.present = true;
  c.lua = board::kFeatures.lua;
  c.smartpanel = board::kFeatures.smartpanel;
  c.gate_identity = std::strcmp(grenton::identity_name(), "clu") != 0;
  read_setup(c, g);
  read_project(c, g);
  read_run(c, g);
  read_ports(c, g);
  read_guarded(c, hold);
}

} // namespace faults
