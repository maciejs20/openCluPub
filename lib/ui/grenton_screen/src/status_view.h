#pragma once

// Logic of the Grenton status screen (docs/grenton.md D-12, plan 2.3): the texts of its lines and
// the count of Grenton irregularities, the same list the web dashboard shows in its Grenton section
// (web/js/status.js grentonIssues – a condition added there is added here too).  No LVGL: the ui
// task fills StatusInput from its snapshots and only sets the label texts.
//
// Pure functions; any thread.  Texts are for the user, so they are Polish.

#include <cstddef>
#include <cstdint>

namespace grenton_screen
{

// What the status screen shows, copied from the grenton status snapshot and the few other sources
// of the dashboard list.  Pointers may be nullptr (treated as an empty text).
struct StatusInput
{
  bool running = false;          // the grenton task published a status
  bool workspace = false;
  bool factory = false;          // the build has the factory constants (grenton_secrets.h)
  bool enabled = false;
  bool project_key_set = false;
  bool files = false;
  bool fs_formatted = false;     // the file partition was formatted at boot (D-25)
  bool devices = false;
  bool udp = false;
  bool tftp_listen = false;
  bool lua_loaded = false;
  bool static_engine = false;    // LITE: the project line says "Projekt", there is no Lua (Z-902)
  const char *phase = nullptr;   // "off", "factory" or "project"
  const char *ip = nullptr;
  std::uint32_t sn = 0;
  const char *lua = nullptr;     // Lua state text of the snapshot
  const char *lua_req = nullptr; // last refused req:, empty when none
  const char *secret_key = nullptr; // Secret Key from the settings (shown only in the factory phase)
  std::uint32_t events_dropped = 0;
  std::uint32_t tree_name_issues = 0;
  std::uint32_t telnet_dropped = 0;
  std::uint32_t lua_heap_denied = 0;
  std::uint32_t lua_heap_failed = 0; // Lua refused for lack of PSRAM (not the limit), Z-187
  bool psram_low = false;            // free PSRAM under cfg::kPsramLowFreeBytes, Z-187
  std::uint32_t remote_too_long = 0;
  bool ip_mismatch = false;
  std::uint8_t om_ip_result = 0xffu;    // grenton_ip::OmIpResult, 0xff = none yet
  std::uint8_t ip_mismatch_reason = 0;  // grenton_ip::IpMismatch
  std::uint8_t ip_config_error = 0;     // net::Status::IpConfigError
  // Further entries of grentonIssues (Z-933, U-05): true = the dashboard lists that entry.  Module list (MD-1).
  bool gate_identity = false;           // CLU_GATE_MODBUS: no module list by design ("Brak modułu" never listed)
  bool devices_file_rejected = false;
  bool devices_file_read_error = false;
  bool sensors_dropped = false;
  bool outputs_refresh_skipped = false;
  bool object_alloc_failed = false;
  // Lua state: the CLU emergency script runs (one entry instead of the loaded-script entries).
  bool lua_emergency = false;
  // Run time of the scripts and the engines.
  bool gate_tcp_map_failed = false;
  bool script_load_error = false;       // static engine: the project did not start
  bool script_anomalies = false;        // static engine: lines not run
  bool script_text_cut = false;         // static engine: texts cut
  bool script_action_errors = false;    // static engine: event action errors
  bool events_no_memory = false;
  bool lua_slice_timeouts = false;
  bool lua_host_errors = false;
  bool lua_error = false;               // an event handler stopped by a Lua error (Z-880)
  // Memory, frames and files.
  bool file_buffer_no_memory = false;
  bool frame_no_memory = false;
  bool pool_full = false;
  bool freedraw_overflow = false;
  bool key_store_failed = false;
  bool client_reports_cloud = false;
  bool client_reports_dropped = false;
  bool therm_no_scheduler = false;
  bool storage_load_failed = false;
  bool object_settings_failed = false;
  bool frames_refused = false;          // frames not opened or rejected
  bool req_queue_full = false;
  bool storage_save_failed = false;
  // SmartPanel emulation counters.
  bool smartpanel_input_dropped = false;
  bool smartpanel_key_undelivered = false;
  bool smartpanel_key_handler_errors = false;
  bool smartpanel_key_remote_failed = false;
  bool smartpanel_therm_ids_refused = false;
  bool smartpanel_therm_req_dropped = false;
  // Value ports, sockets.
  bool value_ports_no_data = false;
  bool tcp_not_listening = false;       // workspace up, TCP port 2001 not open
  bool tcp_dropped = false;
  bool udp_send_failed = false;
};

// Texts of the screen lines.  `secret` is empty outside the factory phase (the label is hidden).
struct StatusLines
{
  char phase[48] = {};
  char ip[32] = {};
  char sn[32] = {};
  char secret[40] = {};
  char lua[96] = {};
  char issues[96] = {};
};

// Number of entries the dashboard lists for the Grenton module (grentonIssues): 1 when the task does
// not run (the dashboard shows only that entry), otherwise every condition that holds.
int issue_count(const StatusInput &in);

// Polish name of a phase: "fabryczna", "projektu" or "wyłączona" (any other text).
const char *phase_text(const char *phase);

// True only in the factory phase: the Secret Key is the label OM needs to add this CLU (D-12).
bool shows_secret_key(const char *phase);

// Fills every line of the screen from `in`.
void format_status(const StatusInput &in, StatusLines &out);

// True when a new snapshot replaces the shown one.  status() returns an empty snapshot when its lock
// is busy; the grenton task never stops once it ran, so a "not running" copy after a running one is
// such a timeout and the screen keeps the previous data for this refresh.
bool accept_snapshot(bool shown_running, bool next_running);

} // namespace grenton_screen
