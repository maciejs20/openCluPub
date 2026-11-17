// Status routes of the web API (docs/api.md):
// GET /api/status   - full panel state (web page, diagnostics)
// GET /health/live  - 200 {"status":"ok"} without login and without data: the process lives and serves HTTP (the
//                     startupPortal health probe, rule "startup-portal.md" ESP32 devices)
// GET /health/ready - 200 {"status":"ready"|"degraded"} / 503 {"status":"not-ready"};
//                     "reason" = the first problem of the highest severity (for alerts), the internal memory
//                     figures and the task stacks
// The handlers only read ready snapshots - no buses and no writes.  The Grenton, plugin and board resource sections
// and the matching /health/ready checks exist only in an image with the CLU emulation (board::kFeatures.clu, G3).
// /api/status is streamed in sections (Z-743) and, on a board with a reply cache, answers from it under load (Z-726,
// cfg::kStatusCacheMs, cfg::kStatusCacheBytes).  The same builder writes the document of the WebSocket status push
// (ws_push_status(), board feature ws_push, operator 2026-11-02).

#include <Arduino.h>

#include <esp_timer.h>
#include <nvs.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <utility>

#include "adc_value.h"
#include "app/app_config.h"
#include "bsp/bsp.h"
#include "bsp/gt911/gt911.h"
#include "bsp/i2c_bus.h"
#include "plugins/plugins.h"
#include "web/api_assets_json.h"
#include "web/api_time.h"
#include "web/api_board.h"
#include "web/api_mqtt.h"
#include "web/api_onewire.h"
#include "web/api_rs485.h"
#include "web/json_reply.h"
#include "web/api_modbus.h"
#include "web/api_screen.h"
#include "web/ws_push.h"
#include "core/build_info.h"
#include "core/boot_marker/boot_marker.h"
#include "core/config_store.h"
#include "core/cpu_load.h"
#include "core/flash_writes.h"
#include "core/fs/fs.h"
#include "core/psram.h"
#include "core/log.h"
#include "core/supervisor.h"
#include "core/sockets.h"
#include "diag/oled_service/oled_service.h"
#include "grenton/grenton.h"
#include "grenton/smartpanel/smartpanel_status.h"
#include "board_status.h"
#include "bsp/board.h"
#include "core/board_status.h"
#include "net/net.h"
#include "power/power_manager.h"
#include "psram_health.h"
#include "web/api_memory_figures.h"
#include "web/api_script.h"
#include "status_hold.h"
#include "ui_display_state.h"
#include "tfbus/tfbus.h"
#include "ui/ui.h"
#include "web/http_server.h"
#include "settings_admin.h"
#include "web/auth.h"
#include "web/http_util.h"
#include "web_load.h"
#include "web/routes.h"
#include "core/uptime.h"

namespace web
{

namespace
{

// Last good copy of the Grenton snapshot: a read that timed out on the status lock is empty (read_ok false, Z-152)
// and the copy is shown instead.  httpd task only (one request at a time), so it needs no lock.
status_hold::Held<grenton::Snapshot> s_grenton_last;

// Fills "device": name, firmware version and build, uptime, reset reason, crash escalation (safe_mode), OTA state.
[[gnu::noinline]] void fill_device(JsonObject o)
{
  const settings::Settings s = config_store::get();
  o["hostname"] = static_cast<const char *>(s.hostname);
  o["version"] = build_info::version();
  o["build_time"] = build_info::build_time();
  o["git"] = build_info::git_rev();
  o["uptime_s"] = uptime::seconds();
  o["reset_reason"] = supervisor::reset_reason_text();
  // Crash-loop escalation object (docs/api.md); its `active` is the former boolean.
  supervisor::fill_safe_mode(o["safe_mode"].to<JsonObject>());
  o["ota_pending"] = supervisor::ota_pending_verify();
  o["config_from_nvs"] = config_store::loaded_from_nvs();
  // A stored record that could not be used: the dashboard asks to save the settings (0.3.22).
  o["config_unreadable"] = config_store::stored_unreadable();
  // The storage partition is mounted (Z-864, audit A1-02); false: no Grenton or plugin files, the dashboard shows it.
  o["storage_mounted"] = core_fs::is_mounted();
  // Why it is not mounted (Z-870): the partition is formatted only when blank or corrupt, else left as it is.
  o["storage_fault"] = fs_recovery::fault_name(core_fs::fault());
  // Existing files that did not open since boot, those with a full descriptor table (EMFILE/ENFILE) and the errno of
  // the last one (Z-881); the dashboard shows a full table.
  const core_fs::OpenFailures opens = core_fs::open_failures();
  o["fs_open_failures"] = opens.failed;
  o["fs_fd_exhausted"] = opens.fd_exhausted;
  o["fs_open_errno"] = opens.last_errno;
  // Log tail of the previous run replayed at this boot as "previous boot:" lines (Z-881): its line count and the
  // restart reason that wrote it; 0 and null after a power-on, a panic or a watchdog reset.
  const applog::PrevTail tail = applog::prev_tail();
  o["prev_log_lines"] = tail.lines;
  if (tail.present)
  {
    o["prev_log_reason"] = supervisor::restart_reason_name(static_cast<supervisor::RestartReason>(tail.reason));
  }
  else
  {
    o["prev_log_reason"] = nullptr;
  }
}

// Name of the port 24 console binding for "net.console_bind" (the `ipconfig` state words; "none" while the saved
// settings apply).
const char *console_bind_name(net::VolatileAddr a)
{
  switch (a)
  {
  case net::VolatileAddr::Static:
    return "static";
  case net::VolatileAddr::DhcpNoAuto:
    return "dhcpnoauto";
  case net::VolatileAddr::Dhcp:
    return "dhcp";
  case net::VolatileAddr::Unbound:
    return "unbound";
  case net::VolatileAddr::None:
    break;
  }
  return "none";
}

// Fills "net.links": one entry per link of the board (Wi-Fi station, access point, Ethernet).
void fill_links(JsonArray out, const net::Status &n)
{
  for (const net::LinkStatus &l : n.links)
  {
    if (l.link == net::Link::None)
    {
      continue;
    }
    JsonObject o = out.add<JsonObject>();
    o["link"] = net_uplink::link_name(l.link);
    o["state"] = net_uplink::link_state_name(l.state);
    o["has_ip"] = l.has_ip;
    o["ip"] = static_cast<const char *>(l.ip);
    o["mac"] = static_cast<const char *>(l.mac);
    o["rssi"] = l.rssi;
    o["speed_mbps"] = l.speed_mbps;
    o["full_duplex"] = l.full_duplex;
    o["clients"] = l.clients;
    o["fault"] = net_uplink::link_fault_name(l.fault);
    if (l.link == net::Link::Eth)
    {
      o["link_downs"] = l.link_downs;
      o["leases"] = l.leases;
      o["phy_unstable"] = l.phy_unstable;
    }
  }
}

// Fills "net.sockets" from the socket accounting (core/sockets.h): total use and lwIP limit, and per service its use,
// maximum and the failed attempts to get a socket since start.
void fill_sockets(JsonObject o)
{
  const sockets::Snapshot snap = sockets::snapshot();
  o["used"] = snap.used;
  o["max"] = snap.max;
  o["tftp_borrow"] = sockets::tftp_wanted();
  JsonArray list = o["services"].to<JsonArray>();
  for (std::uint8_t i = 0; i < static_cast<std::uint8_t>(sockets::Service::Count); ++i)
  {
    JsonObject e = list.add<JsonObject>();
    e["name"] = sockets::name(static_cast<sockets::Service>(i));
    e["used"] = snap.service[i].used;
    e["max"] = snap.service[i].max;
    e["failures"] = snap.service[i].failures;
  }
}

// Fills "net" from the net::status() snapshot (uplink, links, mode, SSID, address, signal, AP clients, Wi-Fi power
// save).
[[gnu::noinline]] void fill_net(JsonObject o)
{
  const net::Status n = net::status();
  o["uplink"] = net_uplink::link_name(n.uplink);
  o["uplink_up"] = n.uplink_up;
  o["service_mode"] = n.service_mode;
  fill_links(o["links"].to<JsonArray>(), n);
  o["mode"] = net::mode_name(n.mode);
  o["ssid"] = static_cast<const char *>(n.ssid);
  o["ip"] = static_cast<const char *>(n.ip);
  o["mac"] = static_cast<const char *>(n.mac);
  o["rssi"] = n.rssi;
  o["ap_active"] = n.ap_active;
  o["ap_clients"] = n.ap_clients;
  o["connected_for_s"] = n.connected_for_s;
  // Błąd zastosowania adresu IP (WiFi.config())
  o["ip_config_error"] = static_cast<uint8_t>(n.ip_config_error);
  o["power_save"] = n.power_save;
  o["console_bind"] = console_bind_name(n.product.volatile_addr);
  fill_sockets(o["sockets"].to<JsonObject>());
}

// Fills "power": power state, seconds to the next transition, inhibit mask, wake cause, CPU clock.
[[gnu::noinline]] void fill_power(JsonObject o)
{
  const power_manager::Status p = power_manager::status();
  o["state"] = power::state_name(p.state);
  if (p.next_transition_ms == UINT32_MAX)
  {
    o["next_transition_s"] = nullptr;
  }
  else
  {
    o["next_transition_s"] = (p.next_transition_ms + 999) / 1000;
  }
  o["inhibit"] = p.inhibit_mask;
  o["backlight_external"] = p.backlight_external;
  o["wake_cause"] = power_manager::wake_cause_name(p.wake_cause);
  o["cpu_mhz"] = getCpuFrequencyMhz();
  o["cpu_mode"] = cpu_clock::mode_name(p.cpu_mode);
}

// Fills "memory": the internal figures of fill_internal_memory() (free, lowest free and largest block, thresholds and
// low states), the old name `internal_min` of the lowest free, PSRAM use with its largest block and the low-PSRAM flag
// of cfg::kPsramLowFreeBytes (Z-187); the PSRAM keys are 0 / false on a board without PSRAM (same keys, G6).
[[gnu::noinline]] void fill_memory(JsonObject o)
{
  fill_internal_memory(o);
  o["internal_min"] = o["internal_min_free"];
  const psram::Stats st = psram::stats();
  o["psram_free"] = st.free;
  o["psram_total"] = st.total;
  o["psram_largest"] = st.largest;
  o["psram_low"] = psram_health::is_low(st.total, st.free, cfg::kPsramLowFreeBytes);
  o["psram_low_threshold"] = cfg::kPsramLowFreeBytes;
}

// Fills "hw.devices": the I2C devices of the board spec (driven by the PCF857x plugin: "ok" when the chip answers)
// and the bsp chips the board has (CH422G expander, board RTC, SSD1306 service OLED, GT911 touch, RGB LCD), each with
// "ok".
void fill_hw_devices(JsonArray devices, const bsp::Status &b)
{
  for (uint8_t i = 0; i < board::kSpec.device_count; ++i)
  {
    JsonObject d = devices.add<JsonObject>();
    d["id"] = board::kSpec.devices[i].id;
    d["title"] = board::kSpec.devices[i].title;
    bool ok = false;
    if constexpr (board::kFeatures.clu && board::kFeatures.i2c_expander)
    {
      ok = std::strcmp(plugins::board_device_state(i), "ok") == 0;
    }
    d["ok"] = ok;
  }
  if (b.has_expander)
  {
    JsonObject d = devices.add<JsonObject>();
    d["id"] = "ch422g";
    d["title"] = "Ekspander CH422G";
    d["ok"] = b.expander;
  }
  if (b.has_rtc)
  {
    JsonObject d = devices.add<JsonObject>();
    // The chip of the board spec (PCF85063 or DS3231).
    d["id"] = board_model::rtc_chip_id(board::kSpec.rtc_chip);
    d["title"] = board_model::rtc_chip_title(board::kSpec.rtc_chip);
    d["ok"] = b.rtc;
  }
  if (b.has_oled)
  {
    JsonObject d = devices.add<JsonObject>();
    // The SSD1306 service OLED (Z-793): ok while the last transfer to it succeeded.
    d["id"] = "ssd1306";
    d["title"] = "Wyświetlacz OLED SSD1306";
    d["ok"] = b.oled;
  }
  if constexpr (board::kFeatures.touch)
  {
    JsonObject d = devices.add<JsonObject>();
    d["id"] = "gt911";
    d["title"] = "Dotyk GT911";
    d["ok"] = b.touch;
  }
  if constexpr (board::kFeatures.display)
  {
    JsonObject d = devices.add<JsonObject>();
    d["id"] = "lcd";
    d["title"] = "Ekran RGB 800×480";
    d["ok"] = b.display;
  }
}

// Fills "hw" from bsp::status(): I2C with its error count, expander, display, touch (with its product id), UI task,
// the device list and the chip revision.  A part the board does not have is left out (absent, not failed): the page
// shows only the keys present.  "expander"/"display"/"touch" stay one more release next to "devices" (docs/api.md).
[[gnu::noinline]] void fill_hw(JsonObject o)
{
  const bsp::Status b = bsp::status();
  o["chip_rev"] = board_status::chip_rev();
  fill_hw_devices(o["devices"].to<JsonArray>(), b);
  if (b.has_i2c)
  {
    o["i2c"] = b.i2c;
    o["i2c_errors"] = i2c_bus::error_count();
  }
  if (b.has_expander)
  {
    o["expander"] = b.expander;
  }
  if (b.has_rtc)
  {
    o["rtc"] = b.rtc;
    o["rtc_time_valid"] = b.rtc_time_valid;
  }
  if constexpr (board::kFeatures.display)
  {
    o["display"] = b.display;
    o["ui"] = ui::running();
    // LVGL pool anomaly: the last chunk could not be allocated (retried every cfg::kLvglChunkRetryMs) or all chunks
    // are used with free memory below the low-water mark; a new screen view may then fail to build.
    const ui::LvglPool pool = ui::lvgl_pool();
    o["ui_memory_low"] = pool.chunk_failed || pool.at_limit;
  }
  if constexpr (board::kFeatures.touch)
  {
    o["touch"] = b.touch;
    if (b.touch)
    {
      o["touch_id"] = static_cast<const char *>(gt911::info().product_id);
    }
  }
}

// Fills "display": on a board with a display the screen state and figures (api_screen.cpp); without one the state
// "none" (image without a screen), the same JSON the page reads from an image built without a screen.
[[gnu::noinline]] void fill_display(JsonObject o)
{
  if constexpr (board::kFeatures.display)
  {
    fill_display_status(o);
  }
  else
  {
    o["state"] = ui_display_state::display_state_name(ui_display_state::DisplayState::None);
  }
}

// Runtime Lua errors of handlers (Z-880): "lua_errors" (count since the project start) and "lua_last_error" (object,
// Lua text, age_s; null while the count is 0).  Both left out when the status lock is busy.  Lua engine only; httpd
// task.
void fill_lua_errors(JsonObject o)
{
  grenton::LuaErrorReport r;
  if (!grenton::copy_lua_errors(r))
  {
    return;
  }
  o["lua_errors"] = r.count;
  if (r.count == 0)
  {
    o["lua_last_error"] = nullptr;
    return;
  }
  JsonObject last = o["lua_last_error"].to<JsonObject>();
  last["object"] = static_cast<const char *>(r.object);
  last["text"] = static_cast<const char *>(r.text);
  last["age_s"] = (static_cast<uint32_t>(millis()) - r.last_ms) / 1000;
}

// Module list diagnostics of the "clu" section (MD-1): devices.json not used (with its Polish reason), removed
// 1-Wire sensors, skipped outputs refresh, object state allocation failures.  httpd task.
void fill_device_flags(JsonObject o, const grenton::Snapshot &g)
{
  o["devices_file_rejected"] = g.devices_file_rejected;
  o["devices_file_read_error"] = g.devices_file_read_error;
  if (g.devices_file_rejected || g.devices_file_read_error)
  {
    char reason[64];
    grenton::copy_devices_file_reason(reason, sizeof reason);
    o["devices_file_reason"] = static_cast<const char *>(reason);
  }
  o["sensors_dropped"] = g.sensors_dropped;
  o["bindings_dropped"] = g.bindings_dropped;
  o["outputs_refresh_skipped"] = g.outputs_refresh_skipped;
  o["object_alloc_failed"] = g.object_alloc_failed;
}

// Loop diagnostics of the "clu" section (Z-104): the last finished 10 s window of the grenton task loop – passes,
// passes per second, average chosen sleep, the input that decided most passes and their count, early wakes, skipped
// waits, the step with the most time and every step's microseconds; null before the first window.  httpd task.
[[gnu::noinline]] void fill_grenton_loop(JsonObject o)
{
  // Copied on the httpd stack: about 120 bytes.
  grenton::task_loop::LoopReport r;
  if (!grenton::copy_loop_report(r))
  {
    o["loop"] = nullptr;
    return;
  }
  JsonObject l = o["loop"].to<JsonObject>();
  l["window_ms"] = r.window_ms;
  l["passes"] = r.passes;
  l["passes_per_s"] = r.window_ms > 0 ? static_cast<double>(r.passes) * 1000.0 / r.window_ms : 0.0;
  l["sleep_avg_ms"] = r.passes > 0 ? static_cast<double>(r.chosen_ms) / r.passes : 0.0;
  const grenton::task_loop::DelayCause cause = grenton::task_loop::top_cause(r);
  l["sleep_cause"] = grenton::task_loop::delay_cause_name(cause);
  l["sleep_cause_passes"] = r.cause_passes[static_cast<std::uint8_t>(cause)];
  l["early_wakes"] = r.early_wakes;
  l["more_waiting"] = r.more_waiting;
  const grenton::task_loop::LoopStep top = grenton::task_loop::top_step(r);
  l["top_step"] = grenton::task_loop::loop_step_name(top);
  l["top_step_us"] = r.step_us[static_cast<std::uint8_t>(top)];
  JsonObject steps = l["steps_us"].to<JsonObject>();
  for (std::uint8_t i = 0; i < static_cast<std::uint8_t>(grenton::task_loop::LoopStep::Count); ++i)
  {
    steps[grenton::task_loop::loop_step_name(static_cast<grenton::task_loop::LoopStep>(i))] = r.step_us[i];
  }
}

// Fills the "clu" section of /api/status (and the SmartPanel keys of `root`).  Reads from the status snapshot.
// Called from the httpd task; the snapshot is protected by status_mu in grenton.cpp.
[[gnu::noinline]] void fill_grenton(JsonObject root, JsonObject o)
{
  const grenton::Snapshot fresh = grenton::status();
  const grenton::Snapshot &g = s_grenton_last.update(fresh.read_ok, fresh);
  // The active Object Manager identity ("clu" or "gate-modbus"); the first object refused by the board's object
  // slots on the last load, else null.
  o["identity"] = grenton::identity_name();
  if (g.slot_overflow_count > 0)
  {
    JsonObject over = o["limit_overflow"].to<JsonObject>();
    over["kind"] = "object_slots";
    over["max"] = g.slot_overflow_max;
    over["name"] = static_cast<const char *>(g.slot_overflow_name);
    over["count"] = g.slot_overflow_count;
  }
  else
  {
    o["limit_overflow"] = nullptr;
  }
  o["running"] = g.running;
  o["enabled"] = g.enabled;
  o["factory"] = g.factory;
  o["project_key_set"] = g.project_key_set;
  o["tftp"] = g.tftp;
  o["files"] = g.files;
  // A formatted partition lost every Grenton file (D-25): shown on the dashboard.
  o["fs_formatted"] = core_fs::formatted_at_boot();
  o["udp"] = g.udp;
  o["tftp_listen"] = g.tftp_listen;
  o["tcp_listen"] = g.tcp_listen;
  o["tcp_clients"] = g.tcp_clients;
  o["qos_link"] = g.qos_link;
  o["tcp_dropped"] = g.tcp_dropped;
  o["devices"] = g.devices;
  fill_device_flags(o, g);
  fill_grenton_loop(o);
  o["workspace"] = g.workspace;
  o["lua_loaded"] = g.lua_loaded;
  o["lua_emergency"] = g.lua_emergency != grenton::EmergencyCause::None;
  // Why: "load_error", "gate_modbus_float" (a GATE ModbusRTU object with float 16/48; its name is in "lua"), or
  // "read_error" (a stored project file existed but could not be read, Z-881).
  o["lua_emergency_cause"] = g.lua_emergency == grenton::EmergencyCause::GateModbusFloat ? "gate_modbus_float"
                             : g.lua_emergency == grenton::EmergencyCause::LoadError  ? "load_error"
                             : g.lua_emergency == grenton::EmergencyCause::ReadError  ? "read_error"
                                                                                       : "none";
  // GATE ModbusServer register map without memory (requests unanswered); always false without the GATE classes.
  bool gate_tcp_map_failed = false;
  if constexpr (grenton::kGateAvailable)
  {
    gate_tcp_map_failed = grenton::gate_tcp_map_failed();
  }
  o["gate_tcp_map_failed"] = gate_tcp_map_failed;
  o["events_dropped"] = g.events_dropped;
  o["event_pass_limits"] = g.event_pass_limits;
  o["events_no_memory"] = g.events_no_memory;
  o["therm_no_scheduler"] = g.therm_no_scheduler;
  o["lua_slice_timeouts"] = g.lua_slice_timeouts;
  o["lua_host_errors"] = g.lua_host_errors;
  if constexpr (board::kFeatures.lua)
  {
    fill_lua_errors(o);
  }
  o["telnet_level"] = g.telnet_level;
  o["telnet_listen"] = g.telnet_listen;
  o["telnet_client"] = g.telnet_client;
  o["telnet_dropped"] = g.telnet_dropped;
  o["telnet_shell_listen"] = g.telnet_shell_listen;
  o["telnet_shell_client"] = g.telnet_shell_client;
  o["telnet_shell_credentials"] = g.telnet_shell_credentials;
  o["clu_log_bytes"] = g.clu_log_bytes;
  o["lua_heap_used"] = g.lua_heap_used;
  o["lua_heap_peak"] = g.lua_heap_peak;
  o["lua_heap_limit"] = g.lua_heap_limit;
  o["lua_heap_denied"] = g.lua_heap_denied;
  o["lua_heap_failed"] = g.lua_heap_failed;
  o["file_buffer_no_memory"] = g.file_buffer_no_memory;
  o["frame_no_memory"] = g.frame_no_memory;
  o["remote_too_long"] = g.remote_too_long;
  o["udp_send_failed"] = g.udp_send_failed;
  o["client_reports_dropped"] = g.client_reports_dropped;
  o["storage_save_failed"] = g.storage_save_failed;
  // Z-864: User Storage load (A3-03), SETTINGS.USR (A3-04), dropped frames (A3-02), lost req: answers (A3-08).
  o["storage_load_failed"] = g.storage_load_failed;
  o["storage_save_blocked"] = g.storage_save_blocked;
  o["key_derived"] = g.key_derived;
  o["key_seed_volatile"] = g.key_seed_volatile;
  o["object_settings_failed"] = g.object_settings_failed;
  o["frames_not_opened"] = g.frames_not_opened;
  o["frames_rejected"] = g.frames_rejected;
  o["frames_refused_from"] = static_cast<const char *>(g.frames_refused_from);
  o["req_queue_full"] = g.req_queue_full;
  o["key_store_failed"] = g.key_store_failed;
  o["client_reports_cloud"] = g.client_reports_cloud;
  // SmartPanel counters and "skin_bg" only on a board with the feature (keys absent otherwise, rule G3).
  if constexpr (board::kFeatures.smartpanel)
  {
    grenton::smartpanel_status::fill(root, o, g);
  }
  o["port_input_overflow"] = g.port_input_overflow;
  o["port_updates_lost"] = g.port_updates_lost;
  o["port_updates_deferred"] = g.port_updates_deferred;
  o["pool_full"] = g.pool_full;
  o["freedraw_overflow"] = g.freedraw_overflow;
  std::uint16_t names = 0;
  std::uint16_t name_issues = 0;
  grenton::element_names_stats(names, name_issues);
  o["tree_names"] = names;
  o["tree_name_issues"] = name_issues;
  // Numeric input ports without data (AnalogIN, 1-Wire sensors; no data source yet, plan step 4.2):
  // the first cfg::kGrentonValueIssuesMax and the full count.  Left out when the snapshot lock is busy.
  grenton::ValuePortIssue issues[cfg::kGrentonValueIssuesMax];
  std::size_t issue_count = 0;
  std::size_t issue_total = 0;
  if (grenton::copy_value_port_issues(issues, cfg::kGrentonValueIssuesMax, issue_count, issue_total))
  {
    o["value_ports_no_data"] = issue_total;
    JsonArray ports = o["value_ports"].to<JsonArray>();
    for (std::size_t i = 0; i < issue_count; ++i)
    {
      JsonObject row = ports.add<JsonObject>();
      row["sn"] = issues[i].sn;
      row["type"] = issues[i].type;
      row["port"] = issues[i].port;
      row["state"] = "no_data";
    }
  }
  o["sn"] = g.sn;
  o["phase"] = static_cast<const char *>(g.phase);
  o["ip"] = static_cast<const char *>(g.ip);
  o["ip_mode"] = static_cast<const char *>(g.ip_mode);
  o["om_ip_addr"] = static_cast<const char *>(g.om_ip_addr);
  o["clu_ip"] = static_cast<const char *>(g.clu_ip);
  o["ip_mismatch"] = g.ip_mismatch;
  // 0xff = no req_set_clu_ip yet; 0-5 = grenton_ip::OmIpResult
  if (g.om_ip_result != 0xffu)
  {
    o["om_ip_result"] = static_cast<int>(g.om_ip_result);
  }
  o["om_ip_pending"] = g.om_ip_pending;
  o["om_req_ip"] = static_cast<const char *>(g.om_req_ip);
  o["ip_mismatch_reason"] = g.ip_mismatch_reason;
  o["lua"] = static_cast<const char *>(g.lua);
  o["lua_req"] = static_cast<const char *>(g.lua_req);
  // The project engine (LITE stage 10): state on either engine; counts and anomalies only of the static engine.
  fill_script(o["script"].to<JsonObject>());
}

// Core label hook of the shared "cpu" object (docs/contract.md section 18): the task layout label of the board,
// "Rdzeń 1 – ekran" with a display, else "Rdzeń 1 – Grenton".  httpd task; returns a literal.
const char *cpu_core_label(uint8_t core)
{
  return board_model::core_label(core, board::kFeatures.display);
}

// The use of the CLU limits in `rt` (Grenton usage, the last good Grenton snapshot, the plugin channels) and the board
// device states of the PCF857x plugin into `states` (kMaxBoardDevices entries; "no_driver" on a board without the
// i2c_expander feature).  httpd task, CLU emulation only.
void fill_clu_usage(board_model::BoardRuntime &rt, const char **states)
{
  const grenton::Usage use = grenton::usage();
  const grenton::Snapshot &g = s_grenton_last.value();
  rt.usage.modules = use.modules;
  rt.usage.sensors = use.sensors;
  rt.usage.object_slots = use.object_slots;
  rt.usage.object_slots_peak = use.object_slots_peak;
  rt.usage.lua_heap = g.lua_heap_used;
  rt.usage.lua_heap_peak = g.lua_heap_peak;
  rt.usage.coroutines = use.coroutines;
  rt.usage.coroutines_peak = use.coroutines_peak;
  rt.usage.mqtt_channels = plugins::mqtt_status().channels;
  if constexpr (board::kFeatures.rs485 && board::kFeatures.modbus)
  {
    rt.usage.modbus_channels = plugins::modbus_status().channels;
  }
  rt.usage.devices_json = use.devices_json;
  if constexpr (board::kFeatures.i2c_expander)
  {
    for (uint8_t i = 0; i < board::kSpec.device_count && i < board_model::kMaxBoardDevices; ++i)
    {
      states[i] = plugins::board_device_state(i);
    }
    rt.device_states = states;
  }
}

// Fills "board" (docs/api.md): the spec, the variant, the boot check and the use of every limit.  The Lua heap comes
// from the last good Grenton snapshot, so fill_grenton() runs first; the bus use comes from fill_board_resources()
// (zero without the CLU emulation).
// httpd task.
[[gnu::noinline]] void fill_board(JsonObject o, const board_model::BusUsageCount &buses)
{
  const board_model::BootFacts &facts = board_status::facts();
  board_model::BoardRuntime rt;
  rt.env = board_status::env();
  rt.flash_chip = facts.flash_physical;
  rt.psram_found = facts.psram_found;
  rt.checks = &board_status::report();
  rt.usage.uart = buses.uart;
  rt.usage.onewire = buses.onewire;
  rt.usage.i2c = buses.i2c;
  // The use of the CLU limits (modules, objects, Lua, plugin channels) only with the CLU emulation; 0 otherwise.
  const char *states[board_model::kMaxBoardDevices] = {};
  if constexpr (board::kFeatures.clu)
  {
    fill_clu_usage(rt, states);
  }
  board_model::fill_board(o, board::kSpec, board::kVariant, rt);
}

// Expander part of "plugins" (docs/api.md): the binding issues of the expander channels appended to `bindings` (and
// counted in binding_issue_count), "expanders_no_memory", "expanders" (every instance with its state) and
// "i2c_buses" (the own I2C buses).
// Only on a board with the i2c_expander feature (docs/architektura.md G3).
void fill_expander_issues(JsonObject o, JsonArray bindings)
{
  const std::size_t issues = plugins::expander_binding_issue_count();
  o["binding_issue_count"] = o["binding_issue_count"].as<int>() + static_cast<int>(issues);
  for (std::size_t i = 0; i < issues; ++i)
  {
    plugins::BindingIssueView v;
    if (!plugins::expander_binding_issue_at(i, v))
    {
      break;
    }
    JsonObject b = bindings.add<JsonObject>();
    b["sn"] = v.sn;
    b["port"] = static_cast<const char *>(v.port != nullptr ? v.port : "");
    b["target"] = static_cast<const char *>(v.target);
    b["issue"] = plugins::binding_issue_name(v.issue);
  }
  o["expanders_no_memory"] = plugins::expander_no_memory();
  JsonArray list = o["expanders"].to<JsonArray>();
  const psram::Array<plugins::ExpanderView> view = psram::make_array<plugins::ExpanderView>(1);
  for (std::size_t i = 0; view && i < plugins::expander_count(); ++i)
  {
    if (plugins::expander_at(i, view[0]))
    {
      JsonObject e = list.add<JsonObject>();
      e["id"] = static_cast<const char *>(view[0].id);
      e["name"] = static_cast<const char *>(view[0].name);
      e["builtin"] = view[0].builtin;
      e["state"] = plugins::pcf_state_name(view[0].state);
    }
  }
  JsonArray buses = o["i2c_buses"].to<JsonArray>();
  for (std::size_t i = 0; i < plugins::own_i2c_count(); ++i)
  {
    plugins::OwnI2cView b;
    if (plugins::own_i2c_at(i, b))
    {
      JsonObject e = buses.add<JsonObject>();
      e["id"] = static_cast<const char *>(b.id);
      e["enabled"] = b.enabled;
      e["running"] = b.running;
      e["failed"] = b.failed;
      e["pin_conflict"] = b.pin_conflict;
    }
  }
}

// Fills "plugins" (docs/api.md): the load state of both files, channel counters, the health decision
// and the lists the dashboard shows as irregularities (binding issues, unused plugin files).
[[gnu::noinline]] void fill_plugins(JsonObject o)
{
  const plugins::PluginHealth health = plugins::health();
  o["channel_count"] = static_cast<int>(plugins::channel_count());
  o["channels_enabled"] = static_cast<int>(plugins::channel_enabled_count());
  o["channels_unavailable"] = static_cast<int>(plugins::unavailable_channel_count());
  o["lua_ready"] = plugins::lua_ready();
  o["board_config"] = plugins::board_config_state_name(plugins::board_config_state());
  o["config"] = plugins::board_config_state_name(plugins::esp32_config_state());
  o["not_started"] = health.not_started;
  o["issue_count"] = health.issue_count;
  o["level"] = plugins::plugin_health_level(health);
  o["adc_errors"] = static_cast<int>(plugins::adc_error_channel_count());
  const plugins::SamplerView sampler = plugins::sampler_view();
  JsonObject s = o["sampler"].to<JsonObject>();
  s["period_ms"] = sampler.period_ms;
  s["missed"] = sampler.missed;
  s["tolerance_ms"] = sampler.tolerance_ms;
  s["last_late_ms"] = sampler.last_late_ms;
  s["pass_max_us"] = sampler.pass_max_us;
  const std::size_t issues = plugins::binding_issue_count();
  o["binding_issue_count"] = static_cast<int>(issues);
  JsonArray bindings = o["binding_issues"].to<JsonArray>();
  for (std::size_t i = 0; i < issues; ++i)
  {
    plugins::BindingIssueView v;
    if (!plugins::binding_issue_at(i, v))
    {
      break;
    }
    JsonObject b = bindings.add<JsonObject>();
    b["sn"] = v.sn;
    b["port"] = static_cast<const char *>(v.port != nullptr ? v.port : "");
    b["target"] = static_cast<const char *>(v.target);
    b["issue"] = plugins::binding_issue_name(v.issue);
    if (v.issue == plugins::BindingIssue::RangeMismatch)
    {
      b["port_range"] = v.port_v;
      b["channel_range"] = static_cast<double>(v.channel_mv) / 1000.0;
      // The inputs this channel would fit, for the advice on the page ("ain4", "ain5").
      JsonArray fit = b["fit"].to<JsonArray>();
      const uint8_t mask = plugins::ain_fit_mask(v.channel_mv);
      for (uint8_t a = 0; a < plugins::kAinBindableCount; ++a)
      {
        if ((mask & (1u << a)) != 0)
        {
          char id[8];
          std::snprintf(id, sizeof id, "ain%u", static_cast<unsigned>(a));
          fit.add(static_cast<const char *>(id));
        }
      }
    }
  }
  if constexpr (board::kFeatures.i2c_expander)
  {
    fill_expander_issues(o, bindings);
  }
  JsonArray files = o["files"].to<JsonArray>();
  for (std::size_t i = 0; i < plugins::plugin_file_issue_count(); ++i)
  {
    plugins::PluginFileIssue f;
    if (plugins::plugin_file_issue_at(i, f))
    {
      JsonObject e = files.add<JsonObject>();
      e["id"] = static_cast<const char *>(f.id);
      e["issue"] = plugins::instance_issue_name(f.issue);
    }
  }
}

// Reply cache of GET /api/status (Z-726): the serialised reply of the last build with its stamp, the duration of
// that build and the replies sent from the cache.  httpd task only, except the atomics below.
struct StatusCache
{
  psram::Array<char> body;
  std::size_t len = 0;
  web_load::CacheStamp stamp;
};
StatusCache s_status_cache;
uint32_t s_status_build_us = 0;
uint32_t s_status_cached = 0;
// Whether a reply is kept and its build time, for the app loop's release step (status_cache_step); a queued release
// work item (exchange: internal RAM).  Written by httpd, read by the app loop.
std::atomic<bool> s_cache_held{false};
std::atomic<uint32_t> s_cache_built_ms{0};
std::atomic<bool> s_cache_release_queued{false};

// Frees the kept reply (httpd task).
void drop_status_cache()
{
  s_status_cache.body.reset();
  s_status_cache.len = 0;
  s_status_cache.stamp.valid = false;
  s_cache_held.store(false, std::memory_order_release);
}

// Work item of status_cache_step (httpd task): frees the kept reply when it is no longer fresh by its age (a request
// in between may have rebuilt it).
void release_status_cache(void *)
{
  s_cache_release_queued.store(false, std::memory_order_release);
  if (!web_load::cache_fresh(s_status_cache.stamp, millis(), cfg::kStatusCacheMs, s_status_cache.stamp.generation))
  {
    drop_status_cache();
  }
}

// Fills the startupPortal keys of the root (rule "startup-portal.md": portalEnabled, portalUrl, portalTokenSet,
// portalState, portalHostname; plus portalHttp and portalRegistry) from the net snapshot; its own frame keeps the
// snapshot copy off handle_status().  A busy net lock gives the empty snapshot, shown as state "unknown".  Writes
// nothing without net::kStartupPortal (net::portal_status() is not defined then).
[[gnu::noinline]] void fill_portal(JsonDocument &doc)
{
  if constexpr (net::kStartupPortal)
  {
    const net::PortalStatus p = net::portal_status();
    doc["portalEnabled"] = p.enabled;
    doc["portalUrl"] = static_cast<const char *>(p.url);
    doc["portalTokenSet"] = p.token_set;
    doc["portalState"] = p.read ? portal_reg::state_name(p.state) : "unknown";
    doc["portalHostname"] = static_cast<const char *>(p.vhost);
    doc["portalHttp"] = p.http_status;
    doc["portalRegistry"] = static_cast<const char *>(p.registry);
  }
}

// Section "config" of /api/status: anomalies of the stored settings (audit decisions of 2026-10-28).
[[gnu::noinline]] void fill_config(JsonObject o)
{
  // Stored fields that failed validation at start and run on their default until the next save (Z-870).
  settings::ReplacedFields rep;
  config_store::replaced_fields(rep);
  JsonArray reset = o["fields_reset"].to<JsonArray>();
  for (uint8_t i = 0; i < rep.count; ++i)
  {
    reset.add(static_cast<const char *>(rep.names[i]));
  }
  // NVS erased under existing files at this start (Z-870): settings and keys of this panel were lost.
  o["nvs_erased"] = boot_marker::state() == boot_mark::State::NvsErased;
  // Few free NVS entries left (Z-870): a rewrite of the settings record may fail.  Absent when NVS gives no figure.
  nvs_stats_t st;
  if (nvs_get_stats(nullptr, &st) == ESP_OK)
  {
    o["nvs_low"] = boot_mark::nvs_low(st.free_entries, cfg::kNvsFreeEntriesWarn);
  }
}

// Refused JSON responses, the reply cache and pacing figures (Z-726), the auth flag and the core dump state of
// /api/status: their own frame keeps the Settings copy out of handle_status().
[[gnu::noinline]] void fill_auth_coredump(JsonDocument &doc)
{
  doc["web"]["json_overflow"] = json_overflow_count();
  doc["web"]["json_nomem"] = json_nomem_count();
  // Counters of the shared login since boot (platform web/auth.h): refusals sent, wrong passwords, 429 lockouts.
  const AuthCounters auth = auth_counters();
  doc["web"]["auth_refused"] = auth.refused;
  doc["web"]["auth_failed"] = auth.failed;
  doc["web"]["auth_locked"] = auth.locked;
  doc["web"]["paced"] = paced_requests();
  doc["web"]["status_build_us"] = s_status_build_us;
  doc["web"]["status_cached"] = s_status_cached;
  const settings::Settings cfg = config_store::get();
  doc["auth"]["enabled"] = settings::admin_password_set(cfg);
  size_t cd_addr = 0;
  size_t cd_size = 0;
  const bool cd = supervisor::coredump_info(cd_addr, cd_size);
  doc["coredump"]["present"] = cd;
  if (cd)
  {
    doc["coredump"]["size"] = cd_size;
  }
}

// Whether a Grenton Secret Key is set (the key itself is only in the config GET); its own frame holds the Settings
// copy, so it never sits on the stack together with the frames of fill_grenton().
[[gnu::noinline]] bool grenton_key_set()
{
  const settings::Settings cfg = config_store::get();
  return cfg.grenton_pass[0] != '\0';
}

// The "clu" section (named "grenton" before 0.10.0) with the SmartPanel keys of the root and, last in "clu", the
// Secret Key flag.
[[gnu::noinline]] void fill_grenton_section(JsonDocument &doc)
{
  fill_grenton(doc.as<JsonObject>(), doc["clu"].to<JsonObject>());
  doc["clu"]["secret_key_set"] = grenton_key_set();
}

// The plugin sections of /api/status (CLU emulation only): "plugins", "mqtt", "onewire", "rs485" and, with RS485 and
// Modbus, "modbus", each written at once.  httpd task.
[[gnu::noinline]] void fill_plugin_sections(JsonReply &r)
{
  JsonDocument &d = r.doc();
  fill_plugins(d["plugins"].to<JsonObject>());
  r.put();
  fill_mqtt_status(d["mqtt"].to<JsonObject>());
  r.put();
  fill_onewire_status(d["onewire"].to<JsonObject>());
  r.put();
  fill_rs485(d["rs485"].to<JsonArray>());
  r.put();
  if constexpr (board::kFeatures.rs485 && board::kFeatures.modbus)
  {
    fill_modbus_status(d["modbus"].to<JsonObject>());
    r.put();
  }
}

// The /api/status reply in sections (Z-743): every top-level member is filled into the reply's section document and
// written at once, so one section is alive at a time; the order is the order of the reply.  httpd task (stack
// cfg::kHttpdStackBytes): every section is filled by a [[gnu::noinline]] function, so only one section's locals sit
// on the stack at a time; inlined together they made a 6032 B frame and overflowed the 8 KB stack (Z-540, 0.3.6).
[[gnu::noinline]] void build_status(JsonReply &r)
{
  JsonDocument &d = r.doc();
  fill_device(d["device"].to<JsonObject>());
  r.put();
  fill_net(d["net"].to<JsonObject>());
  r.put();
  // The portal keys exist only in a build with the startupPortal registration (G6, Z-932).
  if constexpr (net::kStartupPortal)
  {
    fill_portal(d);
    r.put();
  }
  // "time": the shared time status object of the platform (synced, source, local, epoch, last_sync_epoch).
  fill_time_status(d["time"].to<JsonObject>());
  r.put();
  fill_power(d["power"].to<JsonObject>());
  r.put();
  fill_memory(d["memory"].to<JsonObject>());
  r.put();
  // The assets partition exists only on a board with the assets feature; without it the object is left out.
  if constexpr (board::kFeatures.assets)
  {
    fill_assets_status(d["assets"].to<JsonObject>());
    r.put();
  }
  fill_hw(d["hw"].to<JsonObject>());
  r.put();
  fill_display(d["display"].to<JsonObject>());
  r.put();
  // The Grenton section and the board resources (plugin buses) exist only with the CLU emulation (G3: keys absent).
  board_model::BusUsageCount buses{};
  if constexpr (board::kFeatures.clu)
  {
    fill_grenton_section(d);
    r.put();
    buses = fill_board_resources(d["board_resources"].to<JsonObject>());
    r.put();
  }
  fill_board(d["board"].to<JsonObject>(), buses);
  r.put();
  // The TF-Bus module summary only in the tfbus image (G3: key absent elsewhere).
  if constexpr (board::kFeatures.tfbus_slave)
  {
    tfbus::fill_summary(d["tfbus"].to<JsonObject>());
    r.put();
  }
  // Empty while invalid, only "busy" when the result lock stayed busy (Z-165); the request keeps the sampling
  // running (Z-200).
  cpu_load::fill_cpu(d["cpu"].to<JsonObject>(), cpu_core_label);
  r.put();
  // Flash writes per writer since start (espPlatform contract section 22): wear estimate, match with stalls.
  flash_writes::fill(d["flash_writes"].to<JsonObject>());
  r.put();
  supervisor::fill_tasks(d["tasks"].to<JsonArray>());
  r.put();
  supervisor::fill_diag(d["diag"].to<JsonObject>());
  r.put();
  // The plugin sections only with the CLU emulation (its plugin host).
  if constexpr (board::kFeatures.clu)
  {
    fill_plugin_sections(r);
  }
  fill_auth_coredump(d);
  fill_config(d["config"].to<JsonObject>());
  r.put();
}

// Keeps the copy of the reply just sent as the cache with its stamp (Z-726); without a copy (no cache on this board,
// too long, out of memory, failed reply) nothing is kept.  httpd task.
void keep_status_cache(JsonReply &reply, uint32_t now)
{
  psram::Array<char> body;
  std::size_t len = 0;
  if (!reply.take_copy(body, len))
  {
    return;
  }
  s_status_cache.body = std::move(body);
  s_status_cache.len = len;
  s_status_cache.stamp = web_load::CacheStamp{true, now, state_generation()};
  s_cache_built_ms.store(now, std::memory_order_relaxed);
  s_cache_held.store(true, std::memory_order_release);
}

// GET /api/status: the cached reply while it is fresh (cfg::kStatusCacheMs, no state change since, Z-726), otherwise a
// new reply streamed in sections (Z-743) and, on a board with a reply cache (cfg::kStatusCacheBytes), kept for the next
// requests; the previous copy is freed first, so the memory peak stays one copy.  Every request keeps the CPU sampling
// running (Z-200).  httpd task.
esp_err_t handle_status(httpd_req_t *req)
{
  cpu_load::note_viewed();
  const uint32_t now = millis();
  if (web_load::cache_fresh(s_status_cache.stamp, now, cfg::kStatusCacheMs, state_generation()))
  {
    ++s_status_cached;
    return send_json_text(req, 200, s_status_cache.body.get(), s_status_cache.len);
  }
  drop_status_cache();
  const int64_t started = esp_timer_get_time();
  JsonReply reply(req, 200);
  reply.keep_copy(cfg::kStatusCacheBytes);
  build_status(reply);
  const esp_err_t err = reply.finish();
  s_status_build_us = static_cast<uint32_t>(esp_timer_get_time() - started);
  keep_status_cache(reply, now);
  return err;
}

} // namespace

// See web/ws_push_config.h: the GET /api/status document for the WebSocket status push, from the same builder (one
// source of the JSON); a watching page keeps the CPU sampling running like a polling one (Z-200).  Not cached and
// not counted in status_build_us.  httpd task (the push work item); linked only with the ws_push feature.
void ws_push_status(JsonReply &r)
{
  cpu_load::note_viewed();
  build_status(r);
}

namespace
{

// ---------------- /health ----------------

enum class Severity : uint8_t
{
  Ok = 0,
  Degraded,
  Critical, // not-ready, HTTP 503
};

// Worst severity found by /health/ready and the reason of the first check with that severity.
struct Evaluation
{
  Severity worst = Severity::Ok;
  const char *reason = "";
  // Storage of a formatted reason: it lives as long as the evaluation, so `reason` never points at a finished
  // check's local buffer.
  char reason_buf[64] = {};

  // Keeps `why` (a string literal or other static text) when `s` is worse than anything reported so far.
  void report(Severity s, const char *why)
  {
    if (s > worst)
    {
      worst = s;
      reason = why;
    }
  }

  // Formats the reason into reason_buf and keeps it when `s` is worse than anything reported so far.
  [[gnu::format(printf, 3, 4)]] void report_fmt(Severity s, const char *fmt, ...)
  {
    if (s <= worst)
    {
      return;
    }
    va_list args;
    va_start(args, fmt);
    vsnprintf(reason_buf, sizeof reason_buf, fmt, args);
    va_end(args);
    worst = s;
    reason = reason_buf;
  }
};

// GET /health/live: always 200 {"status":"ok"} while the HTTP server answers; no login (the startupPortal probe
// cannot log in) and nothing else in the body.
esp_err_t handle_live(httpd_req_t *req)
{
  JsonDocument doc(psram::json());
  doc["status"] = "ok";
  return send_json(req, 200, doc);
}

// True when the display and touch checks of /health/ready apply: a board with a display whose image has a screen.
bool display_checks_apply()
{
  if constexpr (board::kFeatures.display)
  {
    return ui_display_state::ready_check_hw(ui::display_state());
  }
  else
  {
    return false;
  }
}

// Check "board" of /health/ready: the boot check of the board (chip, flash, partitions) has no error result; an error
// means partitions are not mounted, so the panel works in a reduced range (degraded).
void check_board(JsonObject checks, Evaluation &ev)
{
  const bool board_ok = !board_status::report().has_error();
  checks["board"] = board_ok;
  if (!board_ok)
  {
    ev.report(Severity::Degraded, "board: obraz nie pasuje do płytki (pamięć flash, partycje albo układ)");
  }
}

// Check "rtc" of /health/ready (every board; true without the `rtc` feature): the board RTC answered at the last access
// (boot read or the last write); a failure is Degraded (the clock then waits for SNTP, Z-776, A-110).  A working chip
// without a valid time is not a fault and does not degrade readiness (operator 2026-10-23): only a dashboard warning.
void check_rtc(JsonObject checks, Evaluation &ev, const bsp::Status &b)
{
  const bool ok = !b.has_rtc || b.rtc;
  checks["rtc"] = ok;
  if (!ok)
  {
    ev.report(Severity::Degraded, "rtc: zegar RTC płytki nie odpowiada");
  }
}

// Check "oled" of /health/ready (every board; true without the `oled_service` feature): the SSD1306 service OLED
// answered at its last transfer (the start at boot, then its frames and the final off, Z-793); a missing or failed
// panel is Degraded (the panel itself works, only the 5-minute service screen is lost).
void check_oled(JsonObject checks, Evaluation &ev, const bsp::Status &b)
{
  const bool answers = !b.has_oled || b.oled;
  // A panel that answered but whose screen got no work memory stays dark for this boot (Z-864, audit A6-05).
  bool screen_failed = false;
  if constexpr (board::kFeatures.oled_service)
  {
    screen_failed = oled_service::failed();
  }
  checks["oled"] = answers && !screen_failed;
  if (!answers)
  {
    ev.report(Severity::Degraded, "oled: wyświetlacz OLED nie odpowiada");
  }
  else if (screen_failed)
  {
    ev.report(Severity::Degraded, "oled: ekran serwisowy wyłączony – brak pamięci");
  }
}

// Check "nvs" of /health/ready (every board, Z-870): the NVS was not erased under existing files at this start;
// an erase lost the settings and keys (Degraded until the next start, when the markers are written again).
void check_nvs(JsonObject checks, Evaluation &ev)
{
  const bool erased = boot_marker::state() == boot_mark::State::NvsErased;
  checks["nvs"] = !erased;
  if (erased)
  {
    ev.report(Severity::Degraded, "nvs: ustawienia skasowane przy starcie");
  }
}

// Check "storage" of /health/ready (every board): the LittleFS storage partition is mounted; without it the Grenton
// files, plugin files and Storage are unavailable (Degraded, Z-864, audit A1-02).
void check_storage(JsonObject checks, Evaluation &ev)
{
  const bool mounted = core_fs::is_mounted();
  checks["storage"] = mounted;
  if (!mounted)
  {
    // The reason carries the fault name (Z-870), e.g. "kept_data": files kept, not formatted.
    ev.report_fmt(Severity::Degraded, "storage: pamięć plików niedostępna (%s)",
                  fs_recovery::fault_name(core_fs::fault()));
  }
}

// Checks "i2c" and "expander" of /health/ready, only where the board has the part (bsp::Status has_* flags): the board
// I2C bus did not start, or the CH422G expander does not answer (it is retried by the app loop).  Degraded each.
void check_board_i2c(JsonObject checks, Evaluation &ev, const bsp::Status &b)
{
  if (b.has_i2c)
  {
    checks["i2c"] = b.i2c;
    if (!b.i2c)
    {
      ev.report(Severity::Degraded, "i2c: magistrala I2C płytki nie działa");
    }
  }
  if (b.has_expander)
  {
    checks["expander"] = b.expander;
    if (!b.expander)
    {
      ev.report(Severity::Degraded, "expander: ekspander CH422G nie odpowiada");
    }
  }
}

// Plugin checks of /health/ready (Degraded each): a plugin that did not start, MQTT without a broker, a 1-Wire or
// RS485 bus that does not work.
void check_plugins(JsonObject checks, Evaluation &ev)
{
  const plugins::PluginHealth plug = plugins::health();
  checks["plugins"] = !plug.degraded;
  if (plug.not_started)
  {
    ev.report(Severity::Degraded, "plugins: wtyczka nie wystartowała – konfiguracja odrzucona");
  }
  // MQTT switched on but not working (invalid settings or no broker connection).
  const plugins::MqttStatus mqtt = plugins::mqtt_status();
  checks["mqtt"] = mqtt.level != mqtt_model::Level::Err;
  if (mqtt.level == mqtt_model::Level::Err)
  {
    ev.report(Severity::Degraded, "mqtt: brak połączenia z brokerem");
  }
  // 1-Wire switched on but its bus does not work (no pin, pin conflict, driver, no device, bus error).
  const plugins::OneWireStatus onewire = plugins::onewire_status();
  checks["onewire"] = onewire.level != onewire_model::Level::Err;
  if (onewire.level == onewire_model::Level::Err)
  {
    ev.report(Severity::Degraded, "onewire: magistrala 1-Wire nie działa");
  }
  // An enabled RS485 bus without its driver (UART error, pin conflict).
  const bool rs485_ok = rs485_ready();
  checks["rs485"] = rs485_ok;
  if (!rs485_ok)
  {
    ev.report(Severity::Degraded, "rs485: magistrala RS485 nie działa");
  }
}

// First reason why the Grenton integration is degraded (task_loop::ready_issue); nullptr when none applies.  httpd
// task.
const char *grenton_ready_reason(const grenton::Snapshot &g)
{
  grenton::ScriptReport report;
  grenton::copy_script_report(report);
  grenton::task_loop::ReadyInput in;
  in.enabled = g.enabled;
  in.running = g.running;
  in.emergency = g.lua_emergency != grenton::EmergencyCause::None;
  in.loaded = g.lua_loaded;
  in.load_failed = std::strcmp(report.load_error, "none") != 0;
  in.project_key_set = g.project_key_set;
  in.udp = g.udp;
  in.key_store_failed = g.key_store_failed;
  switch (grenton::task_loop::ready_issue(in))
  {
  case grenton::task_loop::ReadyIssue::Off:
    return "clu: integracja wyłączona – brak stałych fabrycznych albo Secret Key";
  case grenton::task_loop::ReadyIssue::NotRunning:
    return "clu: zadanie emulacji CLU nie działa";
  case grenton::task_loop::ReadyIssue::Emergency:
    return "clu: skrypt awaryjny CLU (błąd ładowania)";
  case grenton::task_loop::ReadyIssue::NoProject:
    return "clu: żaden projekt ani skrypt awaryjny nie działa";
  case grenton::task_loop::ReadyIssue::NoUdp:
    return "clu: gniazdo UDP protokołu CLU nie działa";
  case grenton::task_loop::ReadyIssue::KeyStore:
    return "clu: zapis klucza projektu nieudany";
  case grenton::task_loop::ReadyIssue::None:
    break;
  }
  return nullptr;
}

// Check "clu" of /health/ready (WB-5, D-12; named "grenton" before 0.10.0): Degraded with the first reason that
// applies – the integration off
// (no factory constants or Secret Key), the Grenton task not running, the CLU emergency script, nothing running or no
// UDP socket (Z-893), the project key not stored.  Reads the held snapshot (s_grenton_last, updated here like
// fill_grenton) so a busy status lock is not "not running"; before the first status publish the snapshot reads not
// running (degraded, never 503).  httpd task.
[[gnu::noinline]] void check_grenton(JsonObject checks, Evaluation &ev)
{
  const grenton::Snapshot fresh = grenton::status();
  const grenton::Snapshot &g = s_grenton_last.update(fresh.read_ok, fresh);
  const char *reason = grenton_ready_reason(g);
  checks["clu"] = reason == nullptr;
  if (reason != nullptr)
  {
    ev.report(Severity::Degraded, reason);
  }
}

// Display and touch checks of /health/ready (Critical each), only on an image with a screen: a screen UI left out
// by the crash escalation is not a display fault.  `b` is the board status.
void check_display(JsonObject checks, Evaluation &ev, const bsp::Status &b)
{
  const bool safe = supervisor::disabled(supervisor::Subsystem::Ui);
  // On a no-display image (display.state == "none") these checks are skipped and always pass.
  const bool hw_checks = display_checks_apply();
  checks["display"] = !hw_checks || b.display || safe;
  if (hw_checks && !safe && !b.display)
  {
    ev.report(Severity::Critical, "display: wyświetlacz nie działa");
  }
  checks["touch"] = !hw_checks || b.touch || safe;
  if (hw_checks && !safe && !b.touch)
  {
    ev.report(Severity::Critical, "touch: panel dotykowy nie odpowiada");
  }
}

// GET /health/ready: runs the checks; 503 on a critical problem, otherwise ready or degraded.
esp_err_t handle_ready(httpd_req_t *req)
{
  JsonDocument doc(psram::json());
  Evaluation ev;
  JsonObject checks = doc["checks"].to<JsonObject>();
  const bsp::Status b = bsp::status();
  // Anything the crash escalation left out is "degraded".
  const bool limited = supervisor::safe_mode();
  // The order of the checks is the order of the reasons at the same severity.
  check_display(checks, ev, b);
  checks["safe_mode"] = !limited;
  if (limited)
  {
    ev.report(Severity::Degraded, "safe_mode: tryb awaryjny po serii awarii – część funkcji wyłączona");
  }
  const bool heap_low = supervisor::heap_low();
  checks["memory"] = !heap_low;
  if (heap_low)
  {
    ev.report(Severity::Degraded, "memory: mało wolnej pamięci wewnętrznej");
  }
  const bool stack_low = supervisor::stack_low();
  checks["stack"] = !stack_low;
  if (stack_low)
  {
    ev.report(Severity::Degraded, "stack: zadanie ma mało wolnego stosu");
  }
  const bool auth = settings::admin_password_set(config_store::get());
  checks["auth"] = auth;
  if (!auth)
  {
    ev.report(Severity::Degraded, "auth: brak hasła administratora");
  }
  const bool ota_pending = supervisor::ota_pending_verify();
  checks["firmware_confirmed"] = !ota_pending;
  if (ota_pending)
  {
    ev.report(Severity::Degraded, "firmware: nowa wersja czeka na potwierdzenie");
  }
  // The plugin and Grenton checks only with the CLU emulation.
  if constexpr (board::kFeatures.clu)
  {
    check_plugins(checks, ev);
    check_grenton(checks, ev);
  }

  check_board(checks, ev);
  check_storage(checks, ev);
  check_nvs(checks, ev);
  check_board_i2c(checks, ev, b);
  check_rtc(checks, ev, b);
  check_oled(checks, ev, b);
  // The TF-Bus module (tfbus image only): a UART that did not start or a tripped transmit guard degrades the panel.
  if constexpr (board::kFeatures.tfbus_slave)
  {
    const char *tf = tfbus::fault();
    checks["tfbus"] = tf == nullptr;
    if (tf != nullptr)
    {
      ev.report(Severity::Degraded, tf);
    }
  }

  doc["status"] = ev.worst == Severity::Ok ? "ready" : (ev.worst == Severity::Degraded ? "degraded" : "not-ready");
  doc["reason"] = ev.reason;
  doc["version"] = build_info::version();
  doc["build"] = build_info::git_rev();
  doc["uptime_s"] = uptime::seconds();
  // Memory figures and the task stacks (LITE stage 4c), the same keys as /api/status.
  fill_internal_memory(doc["memory"].to<JsonObject>());
  supervisor::fill_tasks(doc["tasks"].to<JsonArray>());
  // The project engine's state with its anomaly list (LITE stage 10), the same object as grenton.script; only with the
  // CLU emulation.
  if constexpr (board::kFeatures.clu)
  {
    fill_script(doc["script"].to<JsonObject>());
  }
  return send_json(req, ev.worst == Severity::Critical ? 503 : 200, doc);
}

} // namespace

// Registers the status routes (before register_assets).
void register_status(httpd_handle_t server)
{
  static const httpd_uri_t routes[] = {
      {"/api/status", HTTP_GET, handle_status, nullptr},
      {"/health/live", HTTP_GET, handle_live, nullptr},
      {"/health/ready", HTTP_GET, handle_ready, nullptr},
  };
  for (const httpd_uri_t &r : routes)
  {
    register_route(server, r);
  }
}

// Queues the release of the kept /api/status reply on the httpd task once it is older than cfg::kStatusCacheMs, so the
// reply (about 8 KB, internal RAM on a board without PSRAM) is held only while requests come; one item at a time, a
// refused queue is tried again on a later pass.  App loop.
void status_cache_step(uint32_t now)
{
  if (!s_cache_held.load(std::memory_order_acquire) ||
      now - s_cache_built_ms.load(std::memory_order_relaxed) < cfg::kStatusCacheMs ||
      s_cache_release_queued.exchange(true, std::memory_order_acq_rel))
  {
    return;
  }
  if (!queue_httpd_work(&release_status_cache, nullptr))
  {
    s_cache_release_queued.store(false, std::memory_order_release);
  }
}

} // namespace web
