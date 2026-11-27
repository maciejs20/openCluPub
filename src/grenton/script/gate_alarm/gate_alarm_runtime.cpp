// GATE ALARM runtime of the grenton task (docs/gate-alarm/alarm.md 2-5, 3.3, 3.4, 4.1, 5.1, 7.3, D11, D12, D13):
// owns the beWave mapper (lib/clu/clu_bewave_map), installs the alarm port of the Satel objects over it
// (lib/clu/clu_gate_alarm_bridge), drains the gateway slot store of the cluio side (plugins::gate_take), posts the
// commands to its outbox (plugins::gate_publish_post), keeps /gate-alarm/map.json and answers the web requests
// (forget, hub confirmation, map restore).  The decisions live in bewave_map; this file only moves data.
//
// Threads: gate_alarm_step() and every file access on the grenton task; the request, status, view and map copy
// functions of grenton.h from the httpd task (or any task) through s_mu (lock order: s_mu alone, never with another
// lock held).  Module state: the mapper, the map texts and the step flags are grenton-task only; s_status, s_view,
// s_saved (text and length) and s_req are under s_mu; s_settings_changed is atomic (settings listener).

#include "grenton/grenton.h"
#include "grenton/script/script.h"

#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cstring>
#include <iterator>
#include <new>
#include <string>

#include "app/app_config.h"
#include "bewave_runtime.h"
#include "bewave_view.h"
#include "bsp/board.h"
#include "core/config_store.h"
#include "core/flash_writes.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/psram.h"
#include "file_replace.h"
#include "core/rtos_lock.h"
#include "gate_alarm_bridge.h"
#include "gate_alarm_objects.h"
#include "plugins/plugins.h"
#include "retry_gate.h"

namespace grenton
{
namespace
{

constexpr const char *kTag = "gate_alarm";

// Map file paths (docs/gate-alarm/alarm.md 3.3): the directory, the file, its temp file and the damaged copy.
constexpr const char *kMapDir = "/gate-alarm";
constexpr const char *kMapPath = "/gate-alarm/map.json";
// Temp file of file_replace::write_replace (path + kTempSuffix), checked at start by the recovery step.
constexpr const char *kMapTempPath = "/gate-alarm/map.json.tmp";
constexpr const char *kMapBadPath = "/gate-alarm/map.bad";
// Name of the map file in the flash write counter.
constexpr const char *kFlashWriter = "gate_alarm_map";

// Buffers with the NUL.
constexpr std::size_t kMapCap = cfg::kGateAlarmMapFileMax + 1;
constexpr std::size_t kViewCap = cfg::kGateAlarmViewMax + 1;

// One web request to the grenton task.
enum class ReqKind : std::uint8_t
{
  None,
  Forget,
  Confirm,
  Restore,
};

// The request slot (under s_mu): posted by the httpd task, answered by the grenton task.
struct GateRequest
{
  ReqKind kind = ReqKind::None;
  bool pending = false;            // posted, not yet answered
  std::uint32_t id = 0;            // number of the posted request
  std::uint32_t done_id = 0;       // number of the last answered one
  GateAlarmAnswer answer = GateAlarmAnswer::Ok;
  GateAlarmKind forget_kind = GateAlarmKind::Device;
  std::uint16_t nr = 0;
  char mac[32] = {};
  char *text = nullptr;            // restore text (psram::allocate), freed by the grenton task
  std::size_t len = 0;
};

// Mutex of the shared state, created by the grenton task at the first step (null before: callers answer Busy).
std::atomic<SemaphoreHandle_t> s_mu{nullptr};
StaticSemaphore_t s_mu_buf;

// Shared state (under s_mu).
GateAlarmStatus s_status;
GateRequest s_req;
char *s_view = nullptr;    // kViewCap, PSRAM
std::size_t s_view_len = 0;
char *s_saved = nullptr;   // kMapCap, PSRAM: the content of the map file
std::size_t s_saved_len = 0;

// Grenton task only.
bewave_map::Mapper *s_mapper = nullptr;
char *s_scratch = nullptr;              // kMapCap, PSRAM: map text being loaded or saved
plugins::GateSlot *s_slot = nullptr;    // one slot copy, PSRAM (about 1.2 KB, off the stack)
bool s_started = false;
bewave_map::MapSaveState s_save; // table change waiting for a save, save failure (R-2)
retry_gate::RetryGate s_save_retry{cfg::kGateAlarmMapRetryMs}; // after a failed save
bool s_view_dirty = true;
bool s_pub_set = false;
bool s_sub_set = false;
std::uint64_t s_view_sig = 0;
bewave_map::SessionInput s_session; // last session snapshot (reason of State 0)
std::atomic<bool> s_settings_changed{false};
// Answer of the request performed last, kept until it is posted (I1).  Grenton task only.
GateAlarmAnswer s_answer = GateAlarmAnswer::Ok;
std::uint32_t s_answer_id = 0;
bool s_answer_unposted = false;

// Settings listener (any task): only marks the change; the grenton task rereads the settings.
void on_settings(std::uint32_t changed)
{
  if ((changed & config_store::kChangedGateAlarm) != 0)
  {
    s_settings_changed.store(true);
  }
}

// Locks s_mu with the view wait.
rtos::MutexLock lock_shared()
{
  return rtos::MutexLock(s_mu.load(), pdMS_TO_TICKS(cfg::kGateAlarmViewLockWaitMs));
}

// Mapper sizes from cfg and the board plan.
bewave_map::MapperConfig mapper_config()
{
  bewave_map::MapperConfig c;
  c.live_timeout_ms = cfg::kGateAlarmLiveTimeoutMs;
  c.quiet_ms = cfg::kGateAlarmSnapshotQuietMs;
  c.unconfirmed_ms = cfg::kGateAlarmUnconfirmedMs;
  c.queue_depth = board::kGateAlarm.command_queue;
  c.per_target_per_s = cfg::kGateAlarmPerTargetPerS;
  // The gateway outbox takes topics of at most kGateAlarmTopicMax (I2): longer ones fail as LastError 6 at check.
  c.topic_cap = cfg::kGateAlarmTopicMax + 1;
  c.limits = bewave_map::Limits{board::kGateAlarm.devices, board::kGateAlarm.zones, board::kGateAlarm.scenes,
                                board::kGateAlarm.stale_topics, board::kGateAlarm.name_bytes};
  return c;
}

// Mapper settings from the current settings copy (PSRAM); also notes which prefixes are set.  False without memory.
bool read_settings(bewave_map::MapperSettings &out)
{
  const psram::Array<settings::Settings> cur = config_store::copy();
  if (!cur)
  {
    return false;
  }
  const settings::Settings &s = cur[0];
  out.pub_prefix = s.gate_alarm_pub_prefix;
  out.sub_prefix = s.gate_alarm_sub_prefix;
  out.switches = {s.gate_alarm_arm, s.gate_alarm_disarm, s.gate_alarm_outputs, s.gate_alarm_scenes};
  out.local_code = s.gate_alarm_code;
  s_pub_set = s.gate_alarm_pub_prefix[0] != '\0';
  s_sub_set = s.gate_alarm_sub_prefix[0] != '\0';
  return true;
}

// Writes `len` bytes of `text` to the map file through its temp file renamed over the target; counted as a flash
// write.  False on any failure (the old file is kept).
bool write_map_file(const char *text, std::size_t len)
{
  if (!core_fs::present(kMapDir))
  {
    LittleFS.mkdir(kMapDir);
  }
  // espPlatform file_replace writes "<path>.tmp" (kMapTempPath) and renames it over the map (contract 30).
  char vfs[file_replace::kPathMax];
  if (!core_fs::vfs_path(kMapPath, vfs, sizeof vfs) ||
      file_replace::write_replace(vfs, text, len) != file_replace::Result::Ok)
  {
    return false;
  }
  flash_writes::note(kFlashWriter, len);
  return true;
}

// Reads the map file into s_scratch (NUL-terminated); false when it cannot be read or is larger than the buffer.
bool read_map_file(std::size_t &len)
{
  len = 0;
  File f = LittleFS.open(kMapPath, "r");
  if (!f)
  {
    return false;
  }
  const std::size_t size = f.size();
  const bool ok = size < kMapCap && f.read(reinterpret_cast<std::uint8_t *>(s_scratch), size) == size;
  f.close();
  if (ok)
  {
    len = size;
    s_scratch[len] = '\0';
  }
  return ok;
}

// Copies `len` bytes of `text` as the saved map (under s_mu); false when the lock wait ran out.
bool set_saved(const char *text, std::size_t len)
{
  const rtos::MutexLock lock = lock_shared();
  if (!lock.locked())
  {
    return false;
  }
  std::memcpy(s_saved, text, len);
  s_saved[len] = '\0';
  s_saved_len = len;
  return true;
}

// Notes a damaged map file: renamed aside, logged, flagged for the dashboard; the table stays empty.
void note_damaged()
{
  LittleFS.remove(kMapBadPath);
  const bool moved = LittleFS.rename(kMapPath, kMapBadPath);
  LOGE(kTag, "map file damaged, %s; discovery starts from an empty table", moved ? "renamed to map.bad" : "not moved");
  const rtos::MutexLock lock = lock_shared();
  if (lock.locked())
  {
    s_status.map_damaged = true;
  }
}

// Start: recovers a leftover temp file (bewave_map::map_file_step), loads the map; a damaged one goes aside.
void load_map()
{
  const bewave_map::MapFileStep step = bewave_map::map_file_step(core_fs::present(kMapPath),
                                                                 core_fs::present(kMapTempPath));
  if (step.rename_temp && LittleFS.rename(kMapTempPath, kMapPath))
  {
    LOGW(kTag, "map file recovered from its temp file");
  }
  if (step.remove_temp)
  {
    LittleFS.remove(kMapTempPath);
  }
  if (!step.load)
  {
    return;
  }
  std::size_t len = 0;
  if (!read_map_file(len) || s_mapper->load(std::string_view(s_scratch, len)) != bewave_map::LoadResult::Ok)
  {
    note_damaged();
    return;
  }
  set_saved(s_scratch, len);
  LOGI(kTag, "map loaded (%u B)", static_cast<unsigned>(len));
}

// Allocates the PSRAM blocks and the mapper; false (logged) without memory.
bool create()
{
  s_scratch = static_cast<char *>(psram::allocate(kMapCap, "gate_alarm_map"));
  s_saved = static_cast<char *>(psram::allocate(kMapCap, "gate_alarm_saved"));
  s_view = static_cast<char *>(psram::allocate(kViewCap, "gate_alarm_view"));
  s_slot = static_cast<plugins::GateSlot *>(psram::allocate(sizeof(plugins::GateSlot), "gate_alarm_slot"));
  void *mem = psram::allocate(sizeof(bewave_map::Mapper), "gate_alarm_mapper");
  bewave_map::MapperSettings settings;
  if (s_scratch == nullptr || s_saved == nullptr || s_view == nullptr || s_slot == nullptr || mem == nullptr ||
      !read_settings(settings))
  {
    return false;
  }
  new (s_slot) plugins::GateSlot();
  s_mapper = new (mem) bewave_map::Mapper(mapper_config(), std::move(settings));
  return true;
}

// First step: the mutex, the listener, the mapper, the map file and the alarm port.  Without memory the image runs
// degraded: no port, so the Satel objects read State 0 and LastError 2.
void start_runtime()
{
  s_started = true;
  s_mu.store(xSemaphoreCreateMutexStatic(&s_mu_buf));
  if (!config_store::add_listener(on_settings))
  {
    LOGE(kTag, "settings listener not registered: changes apply after a restart");
    config_store::note_listener_missing(kTag);
  }
  if (!create())
  {
    LOGE(kTag, "no memory for the mapper: alarm objects stay disconnected");
    s_mapper = nullptr;
    return;
  }
  load_map();
  gate_alarm_bridge::install(s_mapper);
  const rtos::MutexLock lock = lock_shared();
  if (lock.locked())
  {
    s_status.running = true;
  }
}

// Writes the table when its content differs from the saved map.  Returns what happened (nothing logged here).
bewave_map::SaveOutcome write_map()
{
  std::size_t len = 0;
  if (!bewave_map::write_json(s_mapper->table(), s_scratch, kMapCap, len))
  {
    return bewave_map::SaveOutcome::TooBig;
  }
  if (len == s_saved_len && std::memcmp(s_scratch, s_saved, len) == 0)
  {
    return bewave_map::SaveOutcome::Unchanged;
  }
  if (!write_map_file(s_scratch, len))
  {
    return bewave_map::SaveOutcome::WriteFailed;
  }
  return set_saved(s_scratch, len) ? bewave_map::SaveOutcome::Written : bewave_map::SaveOutcome::CopyBusy;
}

// Saves the waiting table change (bewave_map::record_save, R-2): a failure keeps it waiting and the next try comes
// after cfg::kGateAlarmMapRetryMs; a failure episode is logged once.  Returns the outcome.  Grenton task.
bewave_map::SaveOutcome save_map(std::uint32_t now_ms)
{
  const bewave_map::SaveOutcome o = write_map();
  const bewave_map::SaveVerdict v = bewave_map::record_save(s_save, o);
  if (v.log_failure)
  {
    if (o == bewave_map::SaveOutcome::TooBig)
    {
      LOGE(kTag, "map larger than %u B: not saved", static_cast<unsigned>(cfg::kGateAlarmMapFileMax));
    }
    else
    {
      LOGE(kTag, "map file not written, retried every %u s",
           static_cast<unsigned>(cfg::kGateAlarmMapRetryMs / 1000u));
    }
  }
  if (v.retry)
  {
    s_save_retry.mark(now_ms);
  }
  else
  {
    s_save_retry.reset();
  }
  return o;
}

// Session snapshot → Link input (bewave_map::session_event); returns the gateway's oversize counter.
std::uint32_t step_session(const plugins::GateSession &g)
{
  bewave_map::SessionInput in;
  in.enabled = g.enabled;
  in.pub_prefix_set = s_pub_set;
  in.sub_prefix_set = s_sub_set;
  in.connected = g.connected;
  in.broker_error = g.error != mqtt_model::LastError::None;
  bewave_map::apply_session(*s_mapper, bewave_map::session_event(in));
  s_session = in;
  s_mapper->counters().oversize = g.oversize;
  return g.oversize;
}

// Applies changed settings (switches, code, prefixes, scenes) live.
void step_settings()
{
  if (!s_settings_changed.exchange(false))
  {
    return;
  }
  bewave_map::MapperSettings settings;
  if (!read_settings(settings))
  {
    s_settings_changed.store(true);
    return;
  }
  s_mapper->set_settings(std::move(settings));
  s_view_dirty = true;
}

// A new subscription starts a snapshot; then at most cfg::kGateAlarmSlotsPerPass messages go to the mapper.
// Returns the number of messages taken.
std::size_t step_messages(std::uint32_t now_ms)
{
  if (plugins::gate_take_snapshot_restart())
  {
    s_mapper->table().begin_snapshot(now_ms);
  }
  std::size_t n = 0;
  while (n < cfg::kGateAlarmSlotsPerPass && plugins::gate_take(*s_slot))
  {
    ++n;
    const std::string_view payload(s_slot->payload, s_slot->len);
    if (s_mapper->on_message(s_slot->topic, payload, s_slot->retained, now_ms))
    {
      s_save.dirty = true;
    }
  }
  return n;
}

// Mapper answer of a gateway post: a full outbox or a lost broker retries, a text too long for the gateway is a
// refusal (I2).
bewave_map::PostResult post_result(plugins::GatePost p)
{
  switch (p)
  {
  case plugins::GatePost::Ok:
    return bewave_map::PostResult::Accepted;
  case plugins::GatePost::Refused:
    return bewave_map::PostResult::Refused;
  case plugins::GatePost::Retry:
    break;
  }
  return bewave_map::PostResult::Retry;
}

// Releases the commands allowed now to the gateway outbox; a retried post keeps the command queued.
void step_commands(std::uint32_t now_ms)
{
  while (s_mapper->publish_next(now_ms, [](const bewave_map::Publish &p)
                                { return post_result(plugins::gate_publish_post(p.topic, p.payload)); }))
  {
  }
}

// Performs a forget request.
GateAlarmAnswer do_forget(GateAlarmKind kind, std::uint16_t nr)
{
  const bewave_map::TopicKind k = kind == GateAlarmKind::Device ? bewave_map::TopicKind::Device
                                  : kind == GateAlarmKind::Zone ? bewave_map::TopicKind::Profile
                                                                : bewave_map::TopicKind::Scene;
  switch (s_mapper->table().forget(k, nr))
  {
  case bewave_map::ForgetResult::Ok:
    s_save.dirty = true;
    return GateAlarmAnswer::Ok;
  case bewave_map::ForgetResult::NotMissing:
    return GateAlarmAnswer::NotMissing;
  case bewave_map::ForgetResult::NotFound:
    break;
  }
  return GateAlarmAnswer::NotFound;
}

// Performs a restore request: loads the checked text, then saves it at once.  A failed save answers WriteFailed and
// stays waiting like any table change (the restored table is live), so it is tried again (R-2).
GateAlarmAnswer do_restore(const char *text, std::size_t len, std::uint32_t now_ms)
{
  if (s_mapper->load(std::string_view(text, len)) != bewave_map::LoadResult::Ok)
  {
    return GateAlarmAnswer::WriteFailed;
  }
  LOGI(kTag, "map restored from a backup (%u B)", static_cast<unsigned>(len));
  s_save.dirty = true;
  const bewave_map::SaveOutcome o = save_map(now_ms);
  const bool failed = o == bewave_map::SaveOutcome::TooBig || o == bewave_map::SaveOutcome::WriteFailed;
  return failed ? GateAlarmAnswer::WriteFailed : GateAlarmAnswer::Ok;
}

// Runs one request of the slot copy `r` at `now_ms`.
GateAlarmAnswer do_request(const GateRequest &r, std::uint32_t now_ms)
{
  switch (r.kind)
  {
  case ReqKind::Forget:
    return do_forget(r.forget_kind, r.nr);
  case ReqKind::Confirm:
    if (s_mapper->confirm_hub(r.mac) != bewave_map::ConfirmResult::Ok)
    {
      return GateAlarmAnswer::NotSeen;
    }
    s_save.dirty = true;
    return GateAlarmAnswer::Ok;
  case ReqKind::Restore:
    return do_restore(r.text, r.len, now_ms);
  case ReqKind::None:
    break;
  }
  return GateAlarmAnswer::Busy;
}

// Posts the answer kept in s_answer; false (kept for the next pass) when the lock wait ran out.
bool post_answer()
{
  const rtos::MutexLock lock = lock_shared();
  if (!lock.locked())
  {
    return false;
  }
  s_req.answer = s_answer;
  s_req.done_id = s_answer_id;
  s_req.pending = false;
  s_answer_unposted = false;
  return true;
}

// Takes the pending request (copied, its text handed over); false when none is pending or the lock wait ran out.
bool take_request(GateRequest &r)
{
  const rtos::MutexLock lock = lock_shared();
  if (!lock.locked() || !s_req.pending)
  {
    return false;
  }
  r = s_req;
  s_req.text = nullptr;
  return true;
}

// One step of the request slot (bewave_map::request_step, I1): retry an unposted answer, or take a pending request,
// perform it outside the lock and post its answer.  A taken request is performed exactly once.
void step_requests(std::uint32_t now_ms)
{
  bool pending = false;
  {
    const rtos::MutexLock lock = lock_shared();
    pending = lock.locked() && s_req.pending;
  }
  switch (bewave_map::request_step(s_answer_unposted, pending))
  {
  case bewave_map::RequestStep::PostAnswer:
    post_answer();
    return;
  case bewave_map::RequestStep::Idle:
    return;
  case bewave_map::RequestStep::Take:
    break;
  }
  GateRequest r;
  if (!take_request(r))
  {
    return;
  }
  s_answer = do_request(r, now_ms);
  s_answer_id = r.id;
  s_answer_unposted = true;
  psram::release(r.text);
  post_answer();
  s_view_dirty = true;
}

// Fills the status of the dashboard from the mapper (caller holds s_mu).
void fill_status(GateAlarmStatus &st)
{
  const bewave_map::Link &l = s_mapper->link();
  const bewave_map::QueueCounters &q = s_mapper->queue().counters();
  st.state = l.state();
  st.last_error = static_cast<std::uint8_t>(l.last_error());
  st.snapshot_complete = s_mapper->table().snapshot_complete();
  st.hub_confirmed = l.hub_ok();
  st.map_save_failed = s_save.failed;
  st.jablotron_in_use = gate_alarm_objects::jablotron_in_use();
  st.other_hub = l.other_hub();
  st.hub_seen = !l.seen().empty();
  st.reason = static_cast<std::uint8_t>(bewave_map::state_reason(s_session, l.state(), l.other_hub()));
  st.unknown_values = s_mapper->table().unknown_count();
  st.messages = s_mapper->counters().messages;
  st.unknown = s_mapper->counters().unknown;
  st.oversize = s_mapper->counters().oversize;
  st.over_capacity = s_mapper->table().over_capacity();
  st.sent = q.sent;
  st.coalesced = q.coalesced;
  st.refused = q.refused;
  st.dropped = q.dropped;
  st.unconfirmed = q.unconfirmed;
}

// Change signature of what the view and the status show besides messages (State, LastError, snapshot end, queue
// counters, session, oversize).
std::uint64_t view_signature()
{
  const bewave_map::Link &l = s_mapper->link();
  const bewave_map::QueueCounters &q = s_mapper->queue().counters();
  std::uint64_t sig = l.state_seq();
  sig = sig * 1000003u + l.error_seq();
  sig = sig * 1000003u + (s_mapper->table().snapshot_complete() ? 1u : 0u);
  sig = sig * 1000003u + q.sent + q.refused + q.dropped + q.unconfirmed + q.coalesced;
  sig = sig * 1000003u + (gate_alarm_objects::jablotron_in_use() ? 1u : 0u);
  // The reason of State 0 follows the session; LastError may return to 0 without a new error_seq.
  sig = sig * 1000003u + static_cast<std::uint8_t>(l.last_error());
  sig = sig * 31u + (s_session.enabled ? 1u : 0u) + (s_session.connected ? 2u : 0u) +
        (s_session.pub_prefix_set ? 4u : 0u) + (s_session.sub_prefix_set ? 8u : 0u);
  sig = sig * 1000003u + s_mapper->counters().oversize;
  return sig;
}

// Writes the view (bewave_map::view_json) into s_view with the Jablotron objects of the running script (`state`, null
// without a loaded script); false when it does not fit (caller holds s_mu).  The object list is refreshed with every
// view rebuild, so after a script load it follows within one live system message of the hub.
bool write_view(lua_State *state, std::uint32_t oversize)
{
  const char *names[cfg::kGateAlarmUnsupportedMax] = {};
  bewave_map::ViewExtras x;
  x.oversize = oversize;
  x.unsupported = names;
  x.unsupported_count = state != nullptr ? gate_alarm_objects::jablotron_objects(state, names, std::size(names)) : 0;
  s_view_len = 0;
  const bool ok = bewave_map::view_json(*s_mapper, x,
                                        [](const char *text, std::size_t len)
                                        {
                                          if (s_view_len + len >= kViewCap)
                                          {
                                            return false;
                                          }
                                          std::memcpy(s_view + s_view_len, text, len);
                                          s_view_len += len;
                                          return true;
                                        });
  s_view[ok ? s_view_len : 0] = '\0';
  return ok;
}

// Publishes the status and the view after a change; a busy lock retries in the next pass.
void step_publish(lua_State *state, std::uint32_t oversize)
{
  const std::uint64_t sig = view_signature();
  if (!s_view_dirty && sig == s_view_sig)
  {
    return;
  }
  const rtos::MutexLock lock = lock_shared();
  if (!lock.locked())
  {
    return;
  }
  fill_status(s_status);
  if (!write_view(state, oversize))
  {
    s_view_len = 0;
  }
  s_view_sig = sig;
  s_view_dirty = false;
}

// Posts a request (filled by `fill`) and waits for its answer.  httpd task.
template <typename Fill> GateAlarmAnswer post_and_wait(Fill fill)
{
  if (s_mu.load() == nullptr)
  {
    return GateAlarmAnswer::Busy;
  }
  std::uint32_t id = 0;
  {
    const rtos::MutexLock lock = lock_shared();
    if (!lock.locked() || s_req.pending)
    {
      return GateAlarmAnswer::Busy;
    }
    if (!s_status.running)
    {
      return GateAlarmAnswer::Absent;
    }
    if (!fill(s_req))
    {
      return GateAlarmAnswer::Busy;
    }
    s_req.id = id = s_req.done_id + 1;
    s_req.pending = true;
  }
  for (std::uint32_t waited = 0; waited < cfg::kGateAlarmRequestWaitMs; waited += cfg::kGateAlarmRequestPollMs)
  {
    vTaskDelay(pdMS_TO_TICKS(cfg::kGateAlarmRequestPollMs));
    const rtos::MutexLock lock = lock_shared();
    if (lock.locked() && s_req.done_id == id)
    {
      return s_req.answer;
    }
  }
  return GateAlarmAnswer::Timeout;
}

} // namespace

namespace internal
{

// One pass: start once, then session, settings, requests, messages, timers, commands, map save and the view.
void gate_alarm_step(lua_State *state, std::uint32_t now_ms)
{
  if (!s_started)
  {
    start_runtime();
  }
  if (s_mapper == nullptr)
  {
    return;
  }
  const std::uint32_t oversize = step_session(plugins::gate_session());
  step_settings();
  step_requests(now_ms);
  if (step_messages(now_ms) > 0)
  {
    s_view_dirty = true;
  }
  s_mapper->tick(now_ms);
  step_commands(now_ms);
  if (s_save.dirty && s_save_retry.due(now_ms))
  {
    save_map(now_ms);
  }
  step_publish(state, oversize);
}

} // namespace internal

// Posts a forget request.
GateAlarmAnswer gate_alarm_forget(GateAlarmKind kind, std::uint16_t nr)
{
  return post_and_wait(
      [&](GateRequest &r)
      {
        r.kind = ReqKind::Forget;
        r.forget_kind = kind;
        r.nr = nr;
        return true;
      });
}

// Posts a hub confirmation; a MAC longer than the slot is not the seen hub.
GateAlarmAnswer gate_alarm_confirm_hub(const char *mac)
{
  if (mac == nullptr || std::strlen(mac) >= sizeof(GateRequest::mac))
  {
    return GateAlarmAnswer::NotSeen;
  }
  return post_and_wait(
      [&](GateRequest &r)
      {
        r.kind = ReqKind::Confirm;
        std::strncpy(r.mac, mac, sizeof r.mac - 1);
        r.mac[sizeof r.mac - 1] = '\0';
        return true;
      });
}

// bewave_map::restore_map with the board limits.
bool gate_alarm_restore_check(JsonVariantConst map, char *out, std::size_t cap, std::size_t &len)
{
  return bewave_map::restore_map(map, mapper_config().limits, out, cap, len) == bewave_map::RestoreCheck::Ok;
}

// Copies the text into a block the grenton task frees, then posts it.
GateAlarmAnswer gate_alarm_restore_map(const char *text, std::size_t len)
{
  return post_and_wait(
      [&](GateRequest &r)
      {
        char *copy = static_cast<char *>(psram::allocate(len + 1));
        if (copy == nullptr)
        {
          return false;
        }
        std::memcpy(copy, text, len);
        copy[len] = '\0';
        r.kind = ReqKind::Restore;
        r.text = copy;
        r.len = len;
        return true;
      });
}

// Parses the saved map under s_mu.
bool gate_alarm_map_json(JsonDocument &out)
{
  if (s_mu.load() == nullptr)
  {
    return false;
  }
  const rtos::MutexLock lock = lock_shared();
  return lock.locked() && s_saved_len > 0 && !deserializeJson(out, s_saved, s_saved_len);
}

// Copies the status under s_mu.
bool gate_alarm_status(GateAlarmStatus &out)
{
  if (s_mu.load() == nullptr)
  {
    return false;
  }
  const rtos::MutexLock lock = lock_shared();
  if (lock.locked())
  {
    out = s_status;
  }
  return lock.locked();
}

// Casts back to the lib enum; an out-of-range value has no text.
const char *gate_alarm_reason_text(std::uint8_t reason)
{
  return reason > static_cast<std::uint8_t>(bewave_map::StateReason::NoLiveMessage)
             ? nullptr
             : bewave_map::state_reason_text(static_cast<bewave_map::StateReason>(reason));
}

// Allocates and copies the view under s_mu (the block is as long as the view now is).
char *gate_alarm_view_copy(std::size_t &len)
{
  len = 0;
  if (s_mu.load() == nullptr)
  {
    return nullptr;
  }
  const rtos::MutexLock lock = lock_shared();
  if (!lock.locked() || s_view_len == 0)
  {
    return nullptr;
  }
  char *out = static_cast<char *>(psram::allocate(s_view_len + 1));
  if (out != nullptr)
  {
    std::memcpy(out, s_view, s_view_len + 1);
    len = s_view_len;
  }
  return out;
}

} // namespace grenton
