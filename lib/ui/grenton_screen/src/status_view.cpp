// Grenton status screen logic: line texts and the irregularity count that mirrors the Grenton
// section of the web dashboard (status_view.h).

#include "status_view.h"

#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace grenton_screen
{
namespace
{

// Text of a possibly null pointer.
const char *text_or_empty(const char *text)
{
  return text != nullptr ? text : "";
}

// Cuts an incomplete UTF-8 character from the end of `text` (left by a truncating snprintf), so the screen never
// gets half a Polish letter.
void trim_utf8_tail(char *text)
{
  const std::size_t len = std::strlen(text);
  if (len == 0)
  {
    return;
  }
  std::size_t start = len - 1;
  while (start > 0 && (static_cast<unsigned char>(text[start]) & 0xC0u) == 0x80u)
  {
    --start;
  }
  const auto lead = static_cast<unsigned char>(text[start]);
  const std::size_t need = lead >= 0xF0u ? 4 : (lead >= 0xE0u ? 3 : (lead >= 0xC0u ? 2 : 1));
  if (len - start < need)
  {
    text[start] = '\0';
  }
}

// Lua note prefix of objects without a plugin (stubs); the dashboard lists it as a warning.
constexpr char kStubPrefix[] = "zaślepki";

// Result codes of grenton_ip::OmIpResult and grenton_ip::IpMismatch the dashboard lists (one entry each).
constexpr std::uint8_t kOmIpFirstListed = 1;
constexpr std::uint8_t kOmIpLastListed = 5;
constexpr std::uint8_t kMismatchFirstListed = 1;
constexpr std::uint8_t kMismatchLastListed = 2;

// Number of true flags in `flags`.
int count_true(std::initializer_list<bool> flags)
{
  int n = 0;
  for (const bool f : flags)
  {
    n += f ? 1 : 0;
  }
  return n;
}

// Modules outside the device list from the Lua note "... spoza listy N" (missingModules of the dashboard); 0 when the
// note has none.
bool has_missing_modules(const char *lua)
{
  const char *p = std::strstr(lua, "spoza listy ");
  if (p == nullptr)
  {
    return false;
  }
  p += sizeof "spoza listy " - 1;
  bool digits = false;
  bool non_zero = false;
  for (; *p >= '0' && *p <= '9'; ++p)
  {
    digits = true;
    non_zero = non_zero || *p != '0';
  }
  return digits && non_zero;
}

// GRENTON_SETUP_RULES: workspace, factory key, Secret Key, project key, files, partition, module list.
int setup_issue_count(const StatusInput &in)
{
  return count_true({ !in.workspace, !in.factory, in.factory && !in.enabled, in.enabled && !in.project_key_set,
                      !in.files, in.fs_formatted, !in.devices && !in.gate_identity });
}

// deviceListIssues: devices.json refused or unreadable, sensors removed, outputs refresh skipped, object memory.
int device_issue_count(const StatusInput &in)
{
  return count_true({ in.devices_file_rejected, in.devices_file_read_error, in.sensors_dropped,
                      in.outputs_refresh_skipped, in.object_alloc_failed });
}

// luaStateIssues: not loaded, or the emergency script, or (loaded) objects without a plugin and modules outside the
// device list.
int lua_state_issue_count(const StatusInput &in)
{
  const char *lua = text_or_empty(in.lua);
  if (!in.lua_loaded || in.lua_emergency)
  {
    return 1;
  }
  return count_true({ std::strncmp(lua, kStubPrefix, sizeof kStubPrefix - 1) == 0, has_missing_modules(lua) });
}

// GRENTON_RUN_RULES, scripts and engines part (gate map up to the low PSRAM entry).
int script_issue_count(const StatusInput &in)
{
  const bool lite = in.static_engine;
  return count_true({ in.gate_tcp_map_failed, in.events_dropped > 0, lite && in.script_load_error,
                      lite && in.script_anomalies, lite && in.script_text_cut, lite && in.script_action_errors,
                      in.events_no_memory, in.lua_slice_timeouts, in.lua_host_errors, in.lua_error,
                      in.tree_name_issues > 0, in.telnet_dropped > 0, in.lua_heap_denied > 0,
                      in.lua_heap_failed > 0, in.psram_low });
}

// GRENTON_RUN_RULES, memory, frames, files and SmartPanel part (file buffer up to the thermostat requests).
int runtime_issue_count(const StatusInput &in)
{
  return count_true({ in.file_buffer_no_memory, in.frame_no_memory, text_or_empty(in.lua_req)[0] != '\0',
                      in.pool_full, in.freedraw_overflow, in.key_store_failed, in.client_reports_cloud,
                      in.client_reports_dropped, in.therm_no_scheduler, in.storage_load_failed,
                      in.object_settings_failed, in.frames_refused, in.req_queue_full, in.storage_save_failed,
                      in.smartpanel_input_dropped, in.smartpanel_key_undelivered, in.smartpanel_key_handler_errors,
                      in.smartpanel_key_remote_failed, in.smartpanel_therm_ids_refused,
                      in.smartpanel_therm_req_dropped });
}

// GRENTON_RUN_RULES, ports, sockets and address part: value ports, remote call, TCP, UDP, om.lua mismatch, a listed
// OM result, a listed mismatch reason, an address config error.
int net_issue_count(const StatusInput &in)
{
  return count_true({ in.value_ports_no_data, in.remote_too_long > 0, in.tcp_not_listening, in.tcp_dropped,
                      in.udp_send_failed, in.ip_mismatch,
                      in.om_ip_result >= kOmIpFirstListed && in.om_ip_result <= kOmIpLastListed,
                      in.ip_mismatch_reason >= kMismatchFirstListed && in.ip_mismatch_reason <= kMismatchLastListed,
                      in.ip_config_error != 0 });
}

} // namespace

// Counts the conditions of grentonIssues in web/js/status.js, in the same order.
int issue_count(const StatusInput &in)
{
  if (!in.running)
  {
    return 1;
  }
  const int listen = in.workspace && (!in.udp || !in.tftp_listen) ? 1 : 0;
  return setup_issue_count(in) + device_issue_count(in) + listen + lua_state_issue_count(in) + script_issue_count(in) +
         runtime_issue_count(in) + net_issue_count(in);
}

// Polish phase name for the screen.
const char *phase_text(const char *phase)
{
  const char *p = text_or_empty(phase);
  if (std::strcmp(p, "factory") == 0)
  {
    return "fabryczna";
  }
  if (std::strcmp(p, "project") == 0)
  {
    return "projektu";
  }
  return "wyłączona";
}

// The Secret Key is shown only while the CLU waits to be added to a project.
bool shows_secret_key(const char *phase)
{
  return std::strcmp(text_or_empty(phase), "factory") == 0;
}

// Builds every line; a missing value is shown as "brak", never as an empty placeholder.
void format_status(const StatusInput &in, StatusLines &out)
{
  if (!in.running)
  {
    std::snprintf(out.phase, sizeof out.phase, "%s", "Emulacja CLU nie działa");
  }
  else
  {
    std::snprintf(out.phase, sizeof out.phase, "Faza: %s", phase_text(in.phase));
  }
  // "0.0.0.0" is the address before the first connection (Runtime::ip).
  const char *ip = text_or_empty(in.ip);
  const bool has_ip = ip[0] != '\0' && std::strcmp(ip, "0.0.0.0") != 0;
  std::snprintf(out.ip, sizeof out.ip, "IP: %s", has_ip ? ip : "brak");
  if (in.sn != 0)
  {
    std::snprintf(out.sn, sizeof out.sn, "SN: %lu", static_cast<unsigned long>(in.sn));
  }
  else
  {
    std::snprintf(out.sn, sizeof out.sn, "%s", "SN: brak");
  }
  out.secret[0] = '\0';
  if (in.running && shows_secret_key(in.phase))
  {
    const char *key = text_or_empty(in.secret_key);
    std::snprintf(out.secret, sizeof out.secret, "Secret Key: %s", key[0] != '\0' ? key : "nie ustawiony");
  }
  const char *lua = text_or_empty(in.lua);
  std::snprintf(out.lua, sizeof out.lua, "%s: %s", in.static_engine ? "Projekt" : "Lua",
                lua[0] != '\0' ? lua : "brak danych");
  trim_utf8_tail(out.lua);
  const int issues = issue_count(in);
  if (issues == 0)
  {
    std::snprintf(out.issues, sizeof out.issues, "%s", "Nieprawidłowości: brak");
  }
  else
  {
    std::snprintf(out.issues, sizeof out.issues, "Nieprawidłowości: %d – szczegóły na pulpicie WWW", issues);
  }
}

// Keeps the shown data when a running module suddenly reads as not running (lock timeout).
bool accept_snapshot(bool shown_running, bool next_running)
{
  return next_running || !shown_running;
}

} // namespace grenton_screen
