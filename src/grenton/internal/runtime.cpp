// Runtime state of the grenton module: status snapshot assembly and accessors.
#include "grenton/internal/runtime.h"

#include <Arduino.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "app/app_config.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/rtos_lock.h"
#include "grenton/proto/tcp/tcp.h"
#include "grenton/proto/telnet/telnet_server.h"
#include "bsp/board.h"
#include "grenton/engine.h"
#include "task_loop.h"

// Grenton factory constants and the telnet port 24 login: src/app/grenton_secrets.h (in the repository, operator
// 2026-10-13).
#if __has_include("app/grenton_secrets.h")
#include "app/grenton_secrets.h"
#endif

namespace grenton::internal
{

namespace
{

// Address mode and OM address of the settings as the snapshot shows them; copied from the settings by
// publish_status() only after the listener flagged a change (Z-104: no settings copy per loop pass).
// Grenton task only.
char s_ip_mode[sizeof Snapshot::ip_mode] = {};
char s_om_ip_addr[sizeof Snapshot::om_ip_addr] = {};
// Set by the settings listener (any task), taken by the grenton task.  Starts set: the first
// publication reads the settings.
std::atomic<bool> s_ip_cfg_dirty{true};
// Rate limit of the loop-pass publication (Z-104).  Grenton task only.
task_loop::PublishGate s_publish_gate{cfg::kGrentonStatusPublishMs};
// Successful script loads since start (Snapshot::lua_loads).  Grenton task only.
std::uint32_t s_lua_loads = 0;
// Cause of the running emergency script (note_emergency_cause).  Grenton task only.
EmergencyCause s_emergency_cause = EmergencyCause::LoadError;

// Copies the address mode and the OM address from the settings when the listener flagged a change.
void refresh_ip_settings()
{
  if (!s_ip_cfg_dirty.exchange(false))
  {
    return;
  }
  const settings::Settings cfg = config_store::get();
  std::snprintf(s_ip_mode, sizeof s_ip_mode, "%s", cfg.ip_mode);
  std::snprintf(s_om_ip_addr, sizeof s_om_ip_addr, "%s", cfg.om_ip_addr);
}

} // namespace

// One more successful load.
void count_lua_load()
{
  ++s_lua_loads;
}

// Returns the single Runtime instance of the grenton module (created on first use).
Runtime &runtime()
{
  static Runtime instance;
  return instance;
}

// True when the build contains the factory key, so factory-phase frames can be decrypted.
bool factory_ready()
{
#ifdef SECRET_GRENTON_FACTORY_KEY
  return true;
#else
  return false;
#endif
}

// Helper to determine the lifecycle phase string from runtime state.
static const char *resolve_runtime_phase(const Runtime &rt)
{
  if (!rt.enabled || rt.keys == nullptr)
  {
    return "off";
  }
  return rt.keys->phase() == proto::Phase::Project ? "project" : "factory";
}

// Helper to determine Lua status summary text.
static const char *resolve_runtime_lua_text(const Runtime &rt)
{
  if (rt.lua_ready && rt.lua_note[0] != '\0')
  {
    return rt.lua_note;
  }
  if (rt.scripts_loaded)
  {
    return "wczytana";
  }
  if (rt.lua_ready)
  {
    return "bez skryptów";
  }
  return "brak interpretera";
}

// `n` saturated to the 16-bit field of the snapshot.
static std::uint16_t saturate16(std::uint32_t n)
{
  return task_loop::saturate_count16(n);
}

// Failure counters of the snapshot: failed UDP sends, client reports dropped without memory for their frame (the
// engine adds the ones it refused, engine::fill_status), the Storage save and load state, file buffers and frame
// blocks without memory (Z-515), dropped frames and lost req: answers (Z-864).  Grenton task only.
static void fill_failure_counters(const Runtime &rt, Snapshot &next)
{
  const Workspace *w = rt.work;
  next.udp_send_failed = saturate16(w != nullptr ? w->udp_send.total() : 0);
  next.client_reports_dropped = w != nullptr ? w->client_report_no_memory : 0;
  next.storage_save_failed = w != nullptr && w->storage_save.failing();
  next.file_buffer_no_memory = saturate16(FileStore::buffer_no_memory());
  next.frame_no_memory = saturate16(w != nullptr ? w->frame_memory.total() : 0);
  // Z-864: dropped frames with their last sender (A3-02), the Storage load (A3-03) and the full req: queue (A3-08).
  next.frames_not_opened = saturate16(w != nullptr ? w->frames_not_opened.total() : 0);
  next.frames_rejected = saturate16(w != nullptr ? w->frames_rejected.total() : 0);
  next.frames_dropped_burst =
      saturate16(w != nullptr ? w->frames_drop_burst.open_burst(millis()) : 0);
  if (w != nullptr && w->frames_refused_from != 0)
  {
    in_addr from{};
    from.s_addr = w->frames_refused_from;
    inet_ntoa_r(from, next.frames_refused_from, sizeof next.frames_refused_from);
  }
  next.storage_load_failed = rt.storage_load_failed;
  next.storage_save_blocked = rt.storage_save_blocked;
  next.key_derived = rt.key_derived;
  next.key_seed_volatile = rt.key_seed_volatile;
  next.req_queue_full = rt.req_queue_full;
  // The load counts only while the scripts run (not after a failed reload into the emergency script).
  const bool loaded = rt.scripts_loaded && !rt.emergency_mode;
  next.lua_stubs = loaded ? rt.lua_stubs : 0;
  next.lua_missing_modules = loaded ? rt.lua_missing_modules : 0;
}

// Module list diagnostics of the snapshot (MD-1): devices.json not used, skipped outputs refresh, dropped 1-Wire
// sensors (the object state allocation failures of the module objects come from the engine).  Grenton task only.
static void fill_device_flags(const Runtime &rt, Snapshot &next)
{
  next.devices_file_rejected =
      rt.devices_file == devices::FileLoad::ParseError || rt.devices_file == devices::FileLoad::Rejected;
  next.devices_file_read_error = rt.devices_file == devices::FileLoad::ReadError;
  next.outputs_refresh_skipped = rt.outputs_refresh_skipped;
  next.sensors_dropped = rt.sensors_dropped;
  next.bindings_dropped = rt.bindings_dropped;
}

// Assembles the Snapshot from current runtime state and publishes it under status_mu.  Called from the
// grenton task after every significant state change and, rate-limited, from the loop pass.  Reads no
// file and no settings copy on a normal pass (Z-104): the CLU log size is kept by the file store and
// the address settings are copied only after a change.
void publish_status()
{
  Runtime &rt = runtime();
  Snapshot next;
  next.read_ok = true;
  next.running = true;
  next.enabled = rt.enabled;
  next.factory = factory_ready();
  next.project_key_set = rt.keys != nullptr && rt.keys->has_project();
  next.tftp = rt.tftp;
  next.files = rt.files_ok;
  next.udp = rt.udp_ok;
  next.tftp_listen = rt.tftp_listen_ok;
  next.tcp_listen = tcp::listening();
  next.qos_link = tcp::qos_connected();
  next.tcp_clients = tcp::clients();
  const std::uint32_t tcp_dropped = tcp::dropped();
  next.tcp_dropped = static_cast<std::uint8_t>(tcp_dropped < 0xFFu ? tcp_dropped : 0xFFu);
  next.devices = rt.devices_ok;
  fill_device_flags(rt, next);
  next.workspace = rt.workspace_ok;
  next.lua_loaded = rt.scripts_loaded;
  next.lua_loads = s_lua_loads;
  next.lua_emergency = rt.emergency_mode ? s_emergency_cause : EmergencyCause::None;
  next.clu_log_bytes = (rt.files_ok && rt.files != nullptr)
                           ? static_cast<std::uint32_t>(rt.files->clu_log_bytes())
                           : 0;
  next.telnet_level = static_cast<std::uint8_t>(rt.telnet.user_level() > 0 ? rt.telnet.user_level() : 0);
  next.telnet_listen = telnet_listening();
  next.telnet_client = telnet_has_client();
  next.telnet_dropped = rt.telnet.dropped() + telnet_stalls();
  next.port_input_overflow = rt.port_input_overflow.load(std::memory_order_relaxed);
  next.port_updates_lost = rt.pending_updates.lost();
  next.port_updates_deferred = rt.port_updates_deferred;
  next.remote_too_long = rt.remote_too_long;
  fill_failure_counters(rt, next);
  next.key_store_failed = rt.key_store_failed;
  next.sn = rt.sn;
  std::snprintf(next.phase, sizeof next.phase, "%s", resolve_runtime_phase(rt));
  std::snprintf(next.ip, sizeof next.ip, "%.*s", static_cast<int>(sizeof next.ip) - 1, rt.ip);
  // Address from the CLU (OBJECT:new(0, ip, ...)) and the mismatch check
  std::snprintf(next.clu_ip, sizeof next.clu_ip, "%.*s", static_cast<int>(sizeof next.clu_ip) - 1, rt.clu_ip);
  next.ip_mismatch = grenton_ip::compare_clu_ip(rt.clu_ip, rt.ip) == grenton_ip::CluIpCompare::Differ;
  // Address state reported by OM
  next.om_ip_result = rt.om_ip_result_set ? static_cast<uint8_t>(rt.om_ip_result) : 0xffu;
  next.om_ip_pending = rt.pending_ip.state() == grenton_ip::PendingIpState::Waiting;
  next.ip_mismatch_reason = static_cast<uint8_t>(rt.pending_ip.mismatch());
  std::snprintf(next.om_req_ip, sizeof next.om_req_ip, "%.*s",
                static_cast<int>(sizeof next.om_req_ip) - 1, rt.om_req_ip);
  // Address mode from the settings (shown on openClu), refreshed only after a settings change.
  refresh_ip_settings();
  std::snprintf(next.ip_mode, sizeof next.ip_mode, "%s", s_ip_mode);
  std::snprintf(next.om_ip_addr, sizeof next.om_ip_addr, "%s", s_om_ip_addr);
  const char *lua_text = resolve_runtime_lua_text(rt);
  std::snprintf(next.lua, sizeof next.lua, "%.*s", static_cast<int>(sizeof next.lua) - 1, lua_text);
  std::snprintf(next.lua_req, sizeof next.lua_req, "%.*s", static_cast<int>(sizeof next.lua_req) - 1, rt.req_note);
  // The engine's counters, limits, port 24 and SmartPanel fields, and its suffix of the `lua` text.
  engine::fill_status(next);
  // The gate counts only a stored snapshot: after a lock timeout the next loop pass publishes again.
  if (rt.status_mu == nullptr)
  {
    rt.status = next;
    s_publish_gate.note_published(static_cast<std::uint32_t>(millis()));
    return;
  }
  rtos::MutexLock lock(rt.status_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (lock.locked())
  {
    rt.status = next;
    s_publish_gate.note_published(static_cast<std::uint32_t>(millis()));
  }
}

// Loop-pass publication due (task_loop::PublishGate).  Grenton task.
bool status_publish_due(std::uint32_t now)
{
  return s_publish_gate.due(now);
}

// Records why the emergency script runs (shown with lua_emergency).
void note_emergency_cause(EmergencyCause cause)
{
  s_emergency_cause = cause;
}

// The cause the next snapshot shows while in emergency mode.
EmergencyCause emergency_cause()
{
  return s_emergency_cause;
}

// Flags the address settings for the next publication.  Settings listener, any task.
void note_ip_settings_changed()
{
  s_ip_cfg_dirty.store(true);
}

} // namespace grenton::internal

namespace grenton
{

// Returns a copy of the last published status.  Before the task started (no mutex yet) the copy says
// "not running" with read_ok true, which is the real state; when the mutex stays busy for
// cfg::kGrentonLockWaitMs the copy is empty with read_ok false (Z-152).
Snapshot status()
{
  internal::Runtime &rt = internal::runtime();
  if (rt.status_mu == nullptr)
  {
    Snapshot not_started;
    not_started.read_ok = true;
    return not_started;
  }
  rtos::MutexLock lock(rt.status_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    return {};
  }
  return rt.status;
}

} // namespace grenton
