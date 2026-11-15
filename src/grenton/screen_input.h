#pragma once

// Input of the Grenton status texts of lib/ui/grenton_screen (phase, address lines, the dashboard issue count) from
// the Grenton snapshot: one copy for every screen that shows the Grenton state, the Grenton tab of the service UI
// (src/ui/service/grenton_status.cpp) and the SSD1306 service OLED (src/diag/oled_service/, Z-793).  Header-only, so
// it is compiled only by those screens, whose builds carry grenton_screen (scripts/build/features.py).
//
// Threads: the caller's task; reads only the passed copies, core_fs::formatted_at_boot(), the PSRAM sizes (no
// largest-block walk, Z-200), grenton::element_names_stats() and the copies the dashboard list also reads (Lua error
// report, script report, value-port issues, GATE map flag; each under its own lock with a timeout, Z-933 U-05).

#include <cstdint>
#include <cstring>

#include "app/app_config.h"
#include "core/fs/fs.h"
#include "core/psram.h"
#include "grenton/grenton.h"
#include "net/net.h"
#include "psram_health.h"
#include "status_view.h"

namespace grenton
{

// Flags of the module list, the frames, the files and the SmartPanel counters of `g` (grentonIssues of the dashboard,
// Z-933 U-05).
inline void screen_input_counters(const Snapshot &g, grenton_screen::StatusInput &in)
{
  in.gate_identity = gate_mode();
  in.devices_file_rejected = g.devices_file_rejected;
  in.devices_file_read_error = g.devices_file_read_error;
  in.sensors_dropped = g.sensors_dropped > 0;
  in.outputs_refresh_skipped = g.outputs_refresh_skipped;
  in.object_alloc_failed = g.object_alloc_failed;
  in.lua_emergency = g.lua_emergency != EmergencyCause::None;
  in.events_no_memory = g.events_no_memory > 0;
  in.lua_slice_timeouts = g.lua_slice_timeouts > 0;
  in.lua_host_errors = g.lua_host_errors > 0;
  in.file_buffer_no_memory = g.file_buffer_no_memory > 0;
  in.frame_no_memory = g.frame_no_memory > 0;
  in.pool_full = g.pool_full > 0;
  in.freedraw_overflow = g.freedraw_overflow;
  in.key_store_failed = g.key_store_failed;
  in.client_reports_cloud = g.client_reports_cloud > 0;
  in.client_reports_dropped = g.client_reports_dropped > 0;
  in.therm_no_scheduler = g.therm_no_scheduler;
  in.storage_load_failed = g.storage_load_failed;
  in.object_settings_failed = g.object_settings_failed;
  in.frames_refused = g.frames_not_opened > 0 || g.frames_rejected > 0;
  in.req_queue_full = g.req_queue_full > 0;
  in.storage_save_failed = g.storage_save_failed;
  in.smartpanel_input_dropped = g.smartpanel_input_dropped > 0;
  in.smartpanel_key_undelivered = g.smartpanel_key_undelivered > 0;
  in.smartpanel_key_handler_errors = g.smartpanel_key_handler_errors > 0;
  in.smartpanel_key_remote_failed = g.smartpanel_key_remote_failed > 0;
  in.smartpanel_therm_ids_refused = g.smartpanel_therm_ids_refused > 0;
  in.smartpanel_therm_req_dropped = g.smartpanel_therm_req_dropped > 0;
  in.tcp_not_listening = g.workspace && !g.tcp_listen;
  in.tcp_dropped = g.tcp_dropped > 0;
  in.udp_send_failed = g.udp_send_failed > 0;
}

// Flags of the copies outside the snapshot: Lua errors (Lua engine), the script report (static engine), the GATE
// register map and the value ports without data.  Not inlined so the copies (a few hundred bytes) never share the
// caller's frame.  A lock wait that runs out leaves the flag false for this refresh, like the dashboard leaves the
// field out.
[[gnu::noinline]] inline void screen_input_reports(grenton_screen::StatusInput &in)
{
  if constexpr (board::kFeatures.lua)
  {
    LuaErrorReport r;
    in.lua_error = copy_lua_errors(r) && r.count > 0;
  }
  else if constexpr (board::kFeatures.clu)
  {
    ScriptReport r;
    copy_script_report(r);
    in.script_load_error = r.load_error != nullptr && std::strcmp(r.load_error, "none") != 0;
    in.script_anomalies = r.anomaly_total > 0;
    in.script_text_cut = r.text_cut > 0;
    in.script_action_errors = r.action_errors > 0;
  }
  if constexpr (kGateAvailable)
  {
    in.gate_tcp_map_failed = gate_tcp_map_failed();
  }
  std::size_t count = 0;
  std::size_t total = 0;
  in.value_ports_no_data = copy_value_port_issues(nullptr, 0, count, total) && total > 0;
}

// Fills the grenton_screen input from the snapshot `g`, the network copy `n` (address apply error) and `secret_key`
// (the Secret Key setting shown in the factory phase; nullptr when the screen does not show it).
inline grenton_screen::StatusInput screen_input(const Snapshot &g, const net::Status &n, const char *secret_key)
{
  std::uint16_t names = 0;
  std::uint16_t name_issues = 0;
  element_names_stats(names, name_issues);

  grenton_screen::StatusInput in;
  in.running = g.running;
  in.workspace = g.workspace;
  in.factory = g.factory;
  in.enabled = g.enabled;
  in.project_key_set = g.project_key_set;
  in.files = g.files;
  in.fs_formatted = core_fs::formatted_at_boot();
  in.devices = g.devices;
  in.udp = g.udp;
  in.tftp_listen = g.tftp_listen;
  in.lua_loaded = g.lua_loaded;
  in.static_engine = board::kFeatures.clu && !board::kFeatures.lua;
  in.phase = g.phase;
  in.ip = g.ip;
  in.sn = g.sn;
  in.lua = g.lua;
  in.lua_req = g.lua_req;
  in.secret_key = secret_key;
  in.events_dropped = g.events_dropped;
  in.tree_name_issues = name_issues;
  in.telnet_dropped = g.telnet_dropped;
  in.lua_heap_denied = g.lua_heap_denied;
  in.lua_heap_failed = g.lua_heap_failed;
  // Sizes only, no largest-block walk (Z-200).
  const psram::Stats ps = psram::sizes();
  in.psram_low = psram_health::is_low(ps.total, ps.free, cfg::kPsramLowFreeBytes);
  in.remote_too_long = g.remote_too_long;
  in.ip_mismatch = g.ip_mismatch;
  in.om_ip_result = g.om_ip_result;
  in.ip_mismatch_reason = g.ip_mismatch_reason;
  in.ip_config_error = static_cast<std::uint8_t>(n.ip_config_error);
  screen_input_counters(g, in);
  screen_input_reports(in);
  return in;
}

} // namespace grenton
