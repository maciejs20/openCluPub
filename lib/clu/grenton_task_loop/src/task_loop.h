#pragma once

// Pure decisions of the Grenton task loop: delay calculation, operator request priority,
// discovery, refresh_modules and refresh_config timing, object settings save interval, TFTP close check,
// Lua heap denied logging, Lua advance condition, storage snapshot condition.
// Firmware (src/grenton/task.cpp) reads its state, calls these functions and performs the
// hardware, file, Lua and settings calls itself. No hardware, no logging; any thread, no shared state.

#include <cstdint>

namespace grenton::task_loop
{

// ---------- Delay calculation --------------------------------------------------------------------

// Which source set module_due_left_ms (the firmware takes the shortest of them, Z-104 diagnostics).
enum class ModuleDueSource : std::uint8_t
{
  Outputs,    // a DOUT module deadline (io_din8::outputs_left_ms)
  AoutRamp,   // an AnalogOUT ramp in progress (cfg::kAoutRampPassMs)
  GateModbus, // a GATE ModbusRTU poll or transaction
};

// Inputs for compute_loop_delay().
struct LoopDelayInput
{
  std::uint32_t now = 0;                    // Current millis()
  std::uint32_t max_loop_ms = 0;            // Maximum loop delay (cfg::kGrentonLoopMaxMs)
  bool discovery_armed = false;             // rt.pending.armed
  std::uint32_t discovery_send_at = 0;      // rt.pending.send_at
  bool refresh_modules_armed = false;       // rt.refresh_modules.armed()
  std::uint32_t refresh_modules_left_ms = 0; // rt.refresh_modules.left_ms()
  std::uint32_t module_due_left_ms = UINT32_MAX; // io_din8::outputs_left_ms(); UINT32_MAX = none
  ModuleDueSource module_due_source = ModuleDueSource::Outputs; // which source gave module_due_left_ms
  bool refresh_config_armed = false;        // rt.refresh_config.armed
  std::uint32_t refresh_config_send_at = 0; // rt.refresh_config.send_at
  std::uint32_t tftp_left_ms = UINT32_MAX;  // tftp::Server::timer_left_ms(); UINT32_MAX = no transaction
};

// Computes the loop delay in milliseconds. The delay is at most max_loop_ms, but may be shorter
// if a discovery answer is due, a refresh_modules packet is due (and no discovery is waiting), the
// refresh_config answer is due, a DOUT module deadline (Switch/SwitchOff with a time, Z-501) is due or the TFTP
// retransmission timer runs out (its 100 ms timeout must not be stretched to the loop period, R28).
// When the computed time has already passed, returns 1 ms (minimum delay).
std::uint32_t compute_loop_delay(const LoopDelayInput &in);

// Input that decided the loop delay (Z-104 diagnostics); Max = none was shorter than max_loop_ms.
enum class DelayCause : std::uint8_t
{
  Max = 0,
  Discovery,
  RefreshModules,
  ModuleOutputs,
  AoutRamp,
  GateModbus,
  Tftp,
  RefreshConfig,
  Count,
};

// The delay of compute_loop_delay() and the input that set it (the last one that cut it, in the order of the checks).
struct LoopDelay
{
  std::uint32_t ms = 0;
  DelayCause cause = DelayCause::Max;
};
LoopDelay compute_loop_delay_cause(const LoopDelayInput &in);

// API names: "max", "discovery", "refresh_modules", "module_outputs", "aout_ramp", "gate_modbus", "tftp",
// "refresh_config"; "?" out of range.
const char *delay_cause_name(DelayCause c);

// ---------- Operator request priority ------------------------------------------------------------

enum class RequestAction : std::uint8_t
{
  None = 0,   // No request or only Reload when Forget is also set (Forget wins)
  Forget,     // Forget project requested
  Reload      // Reload scripts requested
};

// Returns which operator request to act on. Forget has priority over Reload.
// `forget_bit` and `reload_bit` are the bit values of grenton::Request (passed by the caller, so the
// library never keeps its own copy of them).
RequestAction decide_operator_request(std::uint8_t requests, std::uint8_t forget_bit, std::uint8_t reload_bit);

// ---------- Discovery send decision --------------------------------------------------------------

// true – the discovery answer should be sent now (armed, UDP socket open, time reached).
bool should_send_discovery(bool armed, int udp_fd, std::uint32_t now, std::uint32_t send_at);

// ---------- Refresh modules send decision --------------------------------------------------------

// true – the refresh_modules answer should be sent now (step() returned true, UDP socket open).
bool should_send_refresh_modules(bool step_result, int udp_fd);

// ---------- Refresh config answer -------------------------------------------------------------------

// The CLU answers req_refresh_config after handle_config_generate(true), which waits _time_delay(1500) in the UDP
// receive task (dump 0xc455c, F-102): the answer leaves 1500 ms after the request, and no other UDP frame is handled
// meanwhile (they wait in the socket).
constexpr std::uint32_t kRefreshConfigDelayMs = 1500;

// Time the refresh_config answer of a request received at `now` is due.
std::uint32_t refresh_config_send_at(std::uint32_t now);

// true – the armed refresh_config answer should be sent now (UDP socket open, `send_at` reached; wrap-safe).
bool should_send_refresh_config(bool armed, int udp_fd, std::uint32_t now, std::uint32_t send_at);

// true - the UDP frames wait in the socket: an armed refresh_config answer stands for the CLU's receive task in
// _time_delay, a req_set_clu_ip waiting for its address bind for the receive task blocked in ipcfg_bind_staticip
// (N:144560-144600).
bool udp_receive_held(bool refresh_config_armed, bool set_clu_ip_bind_wait = false);

// ---------- CONFIG.JSON generation request --------------------------------------------------------

// Delay of the CLU between a generation request (handle_config_generate: the first l_system_loop after the start and
// req_refresh_config) and create_config_json: tickstamp_is_timeout(gen_request_ts, 1000) in l_system_loop
// (dump:377399, F-102).
constexpr std::uint32_t kConfigJsonDelayMs = 1000;

// true - the armed CONFIG.JSON request is due at `now` (strictly more than kConfigJsonDelayMs after `since`, like
// tickstamp_is_timeout; wrap-safe).
bool config_json_due(bool armed, std::uint32_t since, std::uint32_t now);

// ---------- Lua heap denied logging --------------------------------------------------------------

// true – the Lua heap denied counter just became non-zero (first time), so a warning should be logged.
// Updates last_denied_seen to the current denied count.
bool should_log_lua_heap_denied(std::uint32_t &last_denied_seen, std::uint32_t current_denied);

// ---------- Flag rise logging --------------------------------------------------------------------

// true – `current` went from false to true since the last call, so a warning should be logged once
// per episode (a flag that stays set does not log again; clearing it re-arms the warning).
// Updates `last_seen` to `current`.
bool should_log_flag_rise(bool &last_seen, bool current);

// ---------- Counter rise logging -----------------------------------------------------------------

// true - `current` is above `last_seen`, i.e. new occurrences were counted since the last call, so
// one log line covers them (one line per loop pass at most, never one per occurrence inside the VM); a reset of the
// counter (a new project) does not log.
// Updates `last_seen` to `current`.
bool should_log_count_rise(std::uint32_t &last_seen, std::uint32_t current);

// ---------- Lua advance condition ----------------------------------------------------------------

// true – Lua VM should be advanced (VM exists and scripts are loaded).
bool should_advance_lua(bool lua_exists, bool scripts_loaded);

// ---------- Storage snapshot condition -----------------------------------------------------------

// true – a storage snapshot should be taken (files OK, scripts loaded, buffer available).
bool should_take_storage_snapshot(bool files_ok, bool scripts_loaded, bool buffer_available);

// ---------- Port input drain condition -----------------------------------------------------------

// true – the port input event should be delivered to Lua (VM exists and opened).
bool should_deliver_port_input(bool lua_exists, bool lua_opened);


// ---------- Operator request acceptance (Z-152) -------------------------------------------------

// true when grenton::request() records the action.  `status_read_ok` false means the status lock wait ran
// out: the lock exists only once the grenton task was started, so the request is recorded (the task
// reads the request bits without that lock).  With a good read the task must be running.
bool request_accepted(bool status_read_ok, bool running);

// ---------- Socket drain bound (Z-156) -----------------------------------------------------------

// What drain_socket() does after one datagram.
enum class DrainStep : std::uint8_t
{
  Continue = 0, // read the next waiting datagram
  Stop          // the work budget of this pass is used up: the rest waits for the next loop pass
};

// Decision after a datagram: Stop once `now - started` (wrap-safe, ms) reached `budget_ms`
// (cfg::kGrentonLoopMaxMs), so a burst of req: frames that each run Lua never keeps the task from
// blocking in the loop delay, and the idle task of core 0 runs.  The datagram count limit stays
// with the caller.
DrainStep drain_step(std::uint32_t started, std::uint32_t now, std::uint32_t budget_ms);

// What a socket receive result means for the drain loop.
enum class RecvStep : std::uint8_t
{
  Handle = 0, // a datagram with data: handle it, it counts against the per-pass limit
  Skip,       // an empty datagram: consumed, counts against the per-pass limit, nothing to handle
  Done        // nothing waiting (or an error): the pass ends with nothing more waiting
};

// Decision for the result `n` of recvfrom(): > 0 Handle, 0 Skip (an empty datagram is consumed, so a flood of them
// still ends the pass on the count limit and the task sleeps its plain delay, Z-156), < 0 Done.
RecvStep recv_step(long n);

// ---------- Frames queued during req_reset (Z-585) -----------------------------------------------

// Takes one queued datagram without waiting and drops it; true when one was taken.  `ctx` is the caller's.
using TakeQueued = bool (*)(void *ctx);

// The CLU handles req_reset by a reboot in its UDP receive task (UDPs_NewMessage_unsafe type 5), so a frame queued
// meanwhile is lost and never answered.  openClu reloads instead (A-1) and, after the reload and before resp_reset,
// drops what is queued: `take` until it reports nothing or `max` frames were dropped (bounded, so a flood cannot hold
// the task).  Returns the count dropped; frames after it are handled normally (F-43 gate).
unsigned drop_queued(TakeQueued take, void *ctx, unsigned max);

// ---------- Periodic status publication (Z-104) --------------------------------------------------

// Rate limit of the status publication of the loop pass.  Event paths publish at once and call
// note_published(); the loop publishes only when nothing was published for `interval_ms`
// (cfg::kGrentonStatusPublishMs).  Explicit "published once" flag, so a clock value of 0 is a real
// time, not "never".  One owner (grenton task).
class PublishGate
{
public:
  explicit PublishGate(std::uint32_t interval_ms) : interval_ms_(interval_ms) {}

  // true when the loop pass should publish at `now`: never published, or `interval_ms` passed since the
  // last publication.
  bool due(std::uint32_t now) const;
  // Records a publication at `now`.
  void note_published(std::uint32_t now);

private:
  std::uint32_t interval_ms_ = 0;
  bool published_ = false;
  std::uint32_t last_ = 0;
};

// ---------- Load and save failures shown on the dashboard (Z-864) --------------------------------

// Counter `n` of a 16-bit status field: saturates at 65535, a wrapped one would read as few (Z-899).
constexpr std::uint16_t saturate_count16(std::uint32_t n)
{
  return static_cast<std::uint16_t>(n < 0xFFFFu ? n : 0xFFFFu);
}

// What /health/ready check "grenton" reads (Z-893).
struct ReadyInput
{
  bool enabled = false;          // factory constants and Secret Key are there
  bool running = false;          // the Grenton task published a status
  bool emergency = false;        // the CLU emergency script runs
  bool loaded = false;           // the project or the emergency script runs
  bool load_failed = false;      // the engine's load_error is not "none"
  bool project_key_set = false;  // a project was uploaded (not the factory phase)
  bool udp = false;              // the UDP socket of the CLU protocol is open
  bool key_store_failed = false; // the project key could not be stored
  bool awaiting_project = false; // awaiting_project(): no MAIN.LUA and no project key, the OM setup is still ahead
};

// First reason why the integration is degraded, in this order.
enum class ReadyIssue : std::uint8_t
{
  None = 0,
  Off,
  NotRunning,
  Emergency,
  NoProject,
  NoUdp,
  KeyStore,
};

// The issue of `in`.  NoProject: nothing runs although a project was uploaded or a load failed; openClu in the factory
// phase with no failed load has no project to run and is no fault.  While `awaiting_project` the emergency script
// the CLU runs without MAIN.LUA is no issue either (A-130).  Never critical: the caller reports Degraded.
ReadyIssue ready_issue(const ReadyInput &in);

// True while openClu waits for its first project from Object Manager: the CLU emergency script runs because no
// MAIN.LUA is stored (`no_main_file`) and no project key was ever received (`project_key_set` false).  A project that
// was sent and then fails, or a key without files, is not this state (A-130).
bool awaiting_project(bool no_main_file, bool project_key_set);

// True when neither a:\MAIN.LUA (`main_stored`) nor a:\BAD_M.LUA (`bad_main_stored`, a project the CLU set aside
// after a failed start) is stored: the board never had a project, the cause EmergencyCause::NoProject (A-130).
bool no_project_files(bool main_stored, bool bad_main_stored);

// Result of the start-up load of the user Storage file (A3-03).
enum class StorageLoad : std::uint8_t
{
  NoFile = 0, // no file or an empty one: an empty store, nothing lost
  Loaded,     // the boxes came from the file
  Failed,     // the file exists but could not be read (damaged, short, or no memory): the boxes stay empty
};

// Result of the load from what the consumer found (`consumed`) and whether the file read itself failed (`read_failed`:
// the open or a chunk read failed): a failed read is Failed, never NoFile (Z-891).
StorageLoad storage_load_outcome(StorageLoad consumed, bool read_failed);

// true – the unreadable file is kept aside as a bad copy before any save may replace it.
bool storage_keep_bad_copy(StorageLoad result);

// true – the boxes may be saved to the Storage file: the load did not fail, or the unreadable file was kept aside
// (the save then replaces nothing the user could still recover).
bool storage_save_allowed(bool load_failed, bool bad_copy_kept);

// Saves still blocked after the operator's release request (POST /api/grenton/storage/release, Z-874 A3-03): the
// retry of keeping the unreadable file aside succeeded (`kept`) or the operator chose to overwrite it (`overwrite`)
// lifts the block.
bool storage_blocked_after_release(bool kept, bool overwrite);

// What happened to a:\SETTINGS.USR (A3-04).
enum class SettingsEvent : std::uint8_t
{
  RestoreOk = 0, // every record restored (or no file)
  RestoreFailed, // a short, damaged or memory-starved restore
  FlushOk,
  FlushFailed,
};

// true – a:\\SETTINGS.USR may be rewritten: its restore did not fail to read an existing file. The records of such a
// file are not in memory, so a flush would write the file without them (Z-891); the next start of the scripts reads
// it again.
bool object_settings_flush_allowed(bool restore_read_failed);

// New value of the dashboard flag "object settings failed": set by a failed restore or flush, cleared only by a
// successful flush, unchanged by a good restore.
bool object_settings_failed_after(bool was, SettingsEvent event);

// Which copy of a file written by temp + rename to read.
enum class TempSource : std::uint8_t
{
  Missing = 0, // neither exists
  Main,        // the file itself
  Temp         // only the temp exists: a write interrupted before the rename
};
struct TempPick
{
  TempSource source = TempSource::Missing;
  bool remove_temp = false; // a temp left beside the file is stale: remove it
};
// Read choice for a file replaced by temp + rename: the file when it exists (a temp next to it is removed), else the
// temp, else nothing.
TempPick pick_temp_file(bool main_present, bool temp_present);

} // namespace grenton::task_loop
