// Pure decisions of the Grenton task loop (see task_loop.h): delay calculation, operator request
// priority, discovery, refresh_modules and refresh_config timing, object settings save interval, TFTP close check,
// Lua heap denied logging, flag rise logging, Lua advance condition, storage snapshot condition. Mirrors the decisions
// firmware makes in src/grenton/task.cpp so they are covered by native tests.

#include "task_loop.h"

#include <algorithm>
#include <cstddef>

#include "ms_clock.h"

namespace grenton::task_loop
{

// ---------- Delay calculation --------------------------------------------------------------------

namespace
{

// Cuts `d` to `left_ms` (at least 1 ms) with `cause` when it is shorter.
void cut(LoopDelay &d, std::uint32_t left_ms, DelayCause cause)
{
  if (left_ms < d.ms)
  {
    d.ms = left_ms > 0 ? left_ms : 1u;
    d.cause = cause;
  }
}

// Time left to the wrap-safe deadline `at` from `now`; 0 when it passed.
std::uint32_t left_to(std::uint32_t at, std::uint32_t now)
{
  const std::int32_t left = static_cast<std::int32_t>(at - now);
  return left > 0 ? static_cast<std::uint32_t>(left) : 0u;
}

// Cause of a module deadline by its source.
DelayCause module_cause(ModuleDueSource s)
{
  switch (s)
  {
  case ModuleDueSource::AoutRamp:
    return DelayCause::AoutRamp;
  case ModuleDueSource::GateModbus:
    return DelayCause::GateModbus;
  case ModuleDueSource::Outputs:
    break;
  }
  return DelayCause::ModuleOutputs;
}

} // namespace

// Loop delay with its cause: the maximum loop time cut to the next due discovery, refresh-modules send (not while a
// discovery waits), module deadline, TFTP timer or refresh_config answer (at least 1 ms once due).
LoopDelay compute_loop_delay_cause(const LoopDelayInput &in)
{
  LoopDelay d;
  d.ms = in.max_loop_ms;
  if (in.discovery_armed)
  {
    cut(d, left_to(in.discovery_send_at, in.now), DelayCause::Discovery);
  }
  if (in.refresh_modules_armed && !in.discovery_armed)
  {
    cut(d, in.refresh_modules_left_ms, DelayCause::RefreshModules);
  }
  cut(d, in.module_due_left_ms, module_cause(in.module_due_source));
  cut(d, in.tftp_left_ms, DelayCause::Tftp);
  if (in.refresh_config_armed)
  {
    cut(d, left_to(in.refresh_config_send_at, in.now), DelayCause::RefreshConfig);
  }
  return d;
}

// The delay alone.
std::uint32_t compute_loop_delay(const LoopDelayInput &in)
{
  return compute_loop_delay_cause(in).ms;
}

// API names of the causes.
const char *delay_cause_name(DelayCause c)
{
  static constexpr const char *kNames[] = {"max", "discovery", "refresh_modules", "module_outputs", "aout_ramp",
                                           "gate_modbus", "tftp", "refresh_config"};
  const auto i = static_cast<std::size_t>(c);
  return i < sizeof kNames / sizeof kNames[0] ? kNames[i] : "?";
}

// ---------- Operator request priority ------------------------------------------------------------

// Operator request to act on: forget wins over reload; None without either bit.
RequestAction decide_operator_request(std::uint8_t requests, std::uint8_t forget_bit, std::uint8_t reload_bit)
{
  if ((requests & forget_bit) != 0)
  {
    return RequestAction::Forget;
  }
  if ((requests & reload_bit) != 0)
  {
    return RequestAction::Reload;
  }
  return RequestAction::None;
}

// ---------- Discovery send decision --------------------------------------------------------------

// Discovery is sent when armed, the UDP socket is open and its time has come (wrap-safe difference).
bool should_send_discovery(bool armed, int udp_fd, std::uint32_t now, std::uint32_t send_at)
{
  return armed && udp_fd >= 0 && ms_clock::reached(now, send_at);
}

// ---------- Refresh config answer -------------------------------------------------------------------

// The request time plus the CLU delay (wraps with millis()).
std::uint32_t refresh_config_send_at(std::uint32_t now)
{
  return now + kRefreshConfigDelayMs;
}

// Armed, socket open and the send time reached (signed difference: wrap-safe).
bool should_send_refresh_config(bool armed, int udp_fd, std::uint32_t now, std::uint32_t send_at)
{
  return armed && udp_fd >= 0 && ms_clock::reached(now, send_at);
}

// The UDP receive waits while the refresh_config answer is armed or a req_set_clu_ip waits for its bind.
bool udp_receive_held(bool refresh_config_armed, bool set_clu_ip_bind_wait)
{
  return refresh_config_armed || set_clu_ip_bind_wait;
}

// ---------- Refresh modules send decision --------------------------------------------------------

// Refresh modules is sent when the step asked for it and the UDP socket is open.
bool should_send_refresh_modules(bool step_result, int udp_fd)
{
  return step_result && udp_fd >= 0;
}

// ---------- CONFIG.JSON generation request --------------------------------------------------------

// Armed and the unsigned difference past the delay.
bool config_json_due(bool armed, std::uint32_t since, std::uint32_t now)
{
  return armed && now - since > kConfigJsonDelayMs;
}

// ---------- Lua heap denied logging --------------------------------------------------------------

// True once, on the first denied Lua allocation (count rising from 0); keeps the last seen count.
bool should_log_lua_heap_denied(std::uint32_t &last_denied_seen, std::uint32_t current_denied)
{
  if (last_denied_seen == 0 && current_denied > 0)
  {
    last_denied_seen = current_denied;
    return true;
  }
  last_denied_seen = current_denied;
  return false;
}

// ---------- Flag rise logging --------------------------------------------------------------------

// true on a false -> true change of `current`; remembers `current` for the next call.
bool should_log_flag_rise(bool &last_seen, bool current)
{
  const bool rose = current && !last_seen;
  last_seen = current;
  return rose;
}

// ---------- Counter rise logging -----------------------------------------------------------------

// true when the counter grew since the last call (a reset to 0 does not log); remembers `current` for the next call.
bool should_log_count_rise(std::uint32_t &last_seen, std::uint32_t current)
{
  const bool rose = current > last_seen;
  last_seen = current;
  return rose;
}

// ---------- Lua advance condition ----------------------------------------------------------------

// The Lua VM advances only when it exists and the scripts are loaded.
bool should_advance_lua(bool lua_exists, bool scripts_loaded)
{
  return lua_exists && scripts_loaded;
}

// ---------- Storage snapshot condition -----------------------------------------------------------

// A storage snapshot needs the files, the loaded scripts and a free buffer.
bool should_take_storage_snapshot(bool files_ok, bool scripts_loaded, bool buffer_available)
{
  return files_ok && scripts_loaded && buffer_available;
}

// ---------- Port input drain condition -----------------------------------------------------------

// Port input goes to Lua only when the VM exists and is open.
bool should_deliver_port_input(bool lua_exists, bool lua_opened)
{
  return lua_exists && lua_opened;
}

// ---------- Operator request acceptance (Z-152) -------------------------------------------------

// A timed-out status read proves the task was started (see task_loop.h); otherwise `running` decides.
bool request_accepted(bool status_read_ok, bool running)
{
  return !status_read_ok || running;
}

// ---------- Socket drain bound (Z-156) -----------------------------------------------------------

// Stop when the elapsed time (unsigned difference, wrap-safe) reached the budget.
DrainStep drain_step(std::uint32_t started, std::uint32_t now, std::uint32_t budget_ms)
{
  return now - started >= budget_ms ? DrainStep::Stop : DrainStep::Continue;
}

// Chooses the copy to read of a file written by temp + rename.
TempPick pick_temp_file(bool main_present, bool temp_present)
{
  TempPick pick;
  if (main_present)
  {
    pick.source = TempSource::Main;
    pick.remove_temp = temp_present;
  }
  else if (temp_present)
  {
    pick.source = TempSource::Temp;
  }
  return pick;
}

// Maps a recvfrom() result to the drain loop step.
RecvStep recv_step(long n)
{
  if (n > 0)
  {
    return RecvStep::Handle;
  }
  return n == 0 ? RecvStep::Skip : RecvStep::Done;
}

// ---------- Frames queued during req_reset (Z-585) -----------------------------------------------

// Drops queued frames until none is left or `max` were dropped.
unsigned drop_queued(TakeQueued take, void *ctx, unsigned max)
{
  unsigned dropped = 0;
  while (take != nullptr && dropped < max && take(ctx))
  {
    ++dropped;
  }
  return dropped;
}

// ---------- Periodic status publication (Z-104) --------------------------------------------------

// Due before the first publication and when the interval passed since the last one (wrap-safe).
bool PublishGate::due(std::uint32_t now) const
{
  return !published_ || now - last_ >= interval_ms_;
}

// Remembers the time of this publication.
void PublishGate::note_published(std::uint32_t now)
{
  published_ = true;
  last_ = now;
}

// Only a failed load keeps a bad copy.
ReadyIssue ready_issue(const ReadyInput &in)
{
  if (!in.enabled)
  {
    return ReadyIssue::Off;
  }
  if (!in.running)
  {
    return ReadyIssue::NotRunning;
  }
  if (in.emergency && !in.awaiting_project)
  {
    return ReadyIssue::Emergency;
  }
  if (!in.awaiting_project && !in.loaded && (in.load_failed || in.project_key_set))
  {
    return ReadyIssue::NoProject;
  }
  if (!in.udp)
  {
    return ReadyIssue::NoUdp;
  }
  return in.key_store_failed ? ReadyIssue::KeyStore : ReadyIssue::None;
}

// See task_loop.h.
bool awaiting_project(bool no_main_file, bool project_key_set)
{
  return no_main_file && !project_key_set;
}

// See task_loop.h.
bool no_project_files(bool main_stored, bool bad_main_stored)
{
  return !main_stored && !bad_main_stored;
}

// See task_loop.h.
StorageLoad storage_load_outcome(StorageLoad consumed, bool read_failed)
{
  return read_failed ? StorageLoad::Failed : consumed;
}

// See task_loop.h.
bool storage_keep_bad_copy(StorageLoad result)
{
  return result == StorageLoad::Failed;
}

// Blocked only while a failed load left the unreadable file in place.
bool storage_save_allowed(bool load_failed, bool bad_copy_kept)
{
  return !load_failed || bad_copy_kept;
}

// Released by a kept copy or by the operator's overwrite.
bool storage_blocked_after_release(bool kept, bool overwrite)
{
  return !storage_save_allowed(true, kept || overwrite);
}

// Failures set, a good flush clears, a good restore keeps.
bool object_settings_flush_allowed(bool restore_read_failed)
{
  return !restore_read_failed;
}

// See task_loop.h.
bool object_settings_failed_after(bool was, SettingsEvent event)
{
  switch (event)
  {
  case SettingsEvent::RestoreFailed:
  case SettingsEvent::FlushFailed:
    return true;
  case SettingsEvent::FlushOk:
    return false;
  case SettingsEvent::RestoreOk:
    break;
  }
  return was;
}

} // namespace grenton::task_loop
