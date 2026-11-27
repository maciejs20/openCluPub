// MQTT alarm gateway of the gatealarm image (docs/gate-alarm/alarm.md 6.2-6.4): one step of the cluio task on the
// broker session of the MQTT plugin (mqtt_session.cpp) without module channels, mirrors or temperatures.
//
// Receive path: the esp-mqtt client hands every message to on_data() in its own task (mqtt_client data sink); it only
// copies topic, payload and retain flag into the latest-state slot store (lib/plugins/plugins_mqtt_slots) under s_mu
// (wait cfg::kGateAlarmLockWaitMs; a missed lock drops the message and counts it).  The Grenton task takes slots with
// gate_take() (stage 7 parses them).  Only Connected, Disconnected and Error are queued for this task.
//
// Stages of step():
//   1. settings (broker of the MQTT plugin, gate_alarm_pub_prefix and gate_alarm_scenes of the gateway group),
//   2. client life cycle (mqtt_session drive_client),
//   3. connection events: connect -> "online" on <mqtt_prefix>/status (last will "offline"), subscriptions again;
//      disconnect -> subscriptions and queued commands forgotten,
//   4. subscriptions with QoS 1 under <P>: system/tx, devices/+/tx, alarms/#, and scenes/# while gate_alarm_scenes is
//      on; a prefix or scenes change unsubscribes the old filters, empties the slot store and subscribes anew; every
//      new subscription raises the snapshot restart flag for the Grenton side,
//   5. queued commands of the Grenton task (gate_publish_post) published with QoS 1 without retain,
//   6. counters of the receive path logged once per condition, the status and the session snapshot published.
//
// Memory: the working state, the slot store with its slots (cfg::kGateAlarmSlots at most, each about 1.2 KB, on
// demand) and the outbox (board::kGateAlarm.command_queue entries) live in PSRAM only while MQTT is on; they are freed
// after the client stopped, so the data sink never sees a freed store.
//
// Thread safety: s_w belongs to the cluio task; s_w->view and s_w->gate_view, the store and the outbox are read or
// written under s_mu by the client task (on_data), the Grenton task (gate_take, gate_publish_post) and HTTP handlers
// (mqtt_status, gate_session).  The counters written outside the lock are atomics (SRAM).

#include <esp_heap_caps.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>
#include <string_view>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/mem_steps.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "mqtt_slots.h"
#include "mqtt_text.h"
#include "plugins/mqtt/mqtt_client.h"
#include "plugins/mqtt/mqtt_plugin.h"
#include "notify/notify_port.h"
#include "plugins/mqtt/mqtt_session.h"
#include "ms_clock.h"

namespace plugins
{
namespace
{

constexpr const char *kTag = "mqttgate";

// The receive buffer holds the longest gateway PUBLISH whole (no split message), the send buffer the longest command.
static_assert(static_cast<std::size_t>(cfg::kMqttInBufferBytes) >=
                  mqtt_model::publish_frame_max(cfg::kGateAlarmTopicMax, cfg::kGateAlarmPayloadMax),
              "mqtt_in_buffer_bytes below the longest gateway message");
static_assert(static_cast<std::size_t>(cfg::kMqttOutBufferBytes) >=
                  mqtt_model::publish_frame_max(cfg::kGateAlarmTopicMax, cfg::kGateAlarmCommandMax),
              "mqtt_out_buffer_bytes below the longest gateway command");
// The longest filter ("<P>/devices/+/tx") fits the topic buffers.
static_assert(settings::kGateAlarmPrefixMax + sizeof("/devices/+/tx") <= cfg::kGateAlarmTopicMax + 1,
              "gateway filter longer than kGateAlarmTopicMax");
// The CA file of "mqtts://" is read by the channel file code (mqtt_files.cpp), which this image does not link (Z-594).
static_assert(!board::kFeatures.mqtt_tls, "MQTT TLS in the gatealarm image needs the CA file reader (Z-594)");
static_assert(board::kGateAlarm.command_queue > 0, "gatealarm board without a command queue");

// Gateway prefix as stored in the settings.
using Prefix = char[settings::kGateAlarmPrefixMax + 1];

// One command waiting for the broker.
struct OutboxEntry
{
  char topic[cfg::kGateAlarmTopicMax + 1] = {};
  char payload[cfg::kGateAlarmCommandMax + 1] = {};
  uint32_t gen = 0; // connection generation of the post (s_conn_gen)
};

// Working state while MQTT is on (PSRAM): the broker session and the gateway's subscription state.
struct GateWork : mqtt_session::Session
{
  Prefix staged_prefix = {};       // gate_alarm_pub_prefix of the last settings read
  bool staged_scenes = false;      // gate_alarm_scenes of the last settings read
  Prefix sub_prefix = {};          // prefix of the subscriptions in effect
  bool sub_scenes = false;
  bool subscribed = false;         // every filter subscribed with the current connection
  uint32_t next_sub_ms = 0;        // a refused subscription is tried again from this time
  uint32_t rx_seen = 0;            // s_rx value already counted into the session meters
  bool oversize_logged = false;    // receive path conditions logged once per session
  bool full_logged = false;
  bool lock_logged = false;
  OutboxEntry sending;             // command being published (off the cluio stack)
  // Published copies (under s_mu).
  MqttStatus view;
  GateSession gate_view;
};

// Largest single block a session allocates: the working state, the client task stack, the event queue storage, the
// outbox or one slot.
constexpr uint32_t kSessionBlockBytes = [] {
  std::size_t most = sizeof(GateWork);
  const std::size_t queue = cfg::kMqttEventQueueLen * sizeof(mqtt::Event);
  const std::size_t outbox = board::kGateAlarm.command_queue * sizeof(OutboxEntry);
  most = queue > most ? queue : most;
  most = outbox > most ? outbox : most;
  most = cfg::kTaskMqttClient.stack_bytes > most ? cfg::kTaskMqttClient.stack_bytes : most;
  return static_cast<uint32_t>(most);
}();

GateWork *s_w = nullptr;
mqtt_slots::SlotStore *s_store = nullptr;
OutboxEntry *s_outbox = nullptr;
uint8_t s_out_head = 0;
uint8_t s_out_count = 0;
StaticSemaphore_t s_mu_buf;
SemaphoreHandle_t s_mu = nullptr;
std::atomic<bool> s_ready{false};
std::atomic<bool> s_connected{false};
std::atomic<bool> s_snapshot_restart{false};
std::atomic<uint32_t> s_lock_drops{0};
std::atomic<uint32_t> s_outbox_drops{0};
std::atomic<uint32_t> s_snapshot_restarts{0};
std::atomic<uint32_t> s_rx{0};
// Connection generation: raised by the cluio task at every disconnection, after s_connected went false; a post reads
// it before s_connected, so a command accepted for a connection carries that connection's number (R-6).
std::atomic<uint32_t> s_conn_gen{0};

// Creates the slot store in PSRAM (its slots too, from PSRAM only); nullptr without memory.
mqtt_slots::SlotStore *make_store()
{
  void *mem = psram::try_allocate(sizeof(mqtt_slots::SlotStore));
  if (mem == nullptr)
  {
    return nullptr;
  }
  return new (mem) mqtt_slots::SlotStore(cfg::kGateAlarmSlots, cfg::kGateAlarmPayloadMax, cfg::kGateAlarmTopicMax,
                                         mqtt_slots::Allocator{&psram::try_allocate, &psram::release});
}

// Destroys a store of make_store() and every slot it holds.
void free_store(mqtt_slots::SlotStore *st)
{
  if (st != nullptr)
  {
    st->~SlotStore();
    psram::release(st);
  }
}

// Data sink (client task): copies the message into its slot; an empty topic, a negative length or a split message is
// counted as oversize by the store.  No logging here: the client task is not ours to slow down.
void on_data(const mqtt::DataView &v)
{
  s_rx.fetch_add(1, std::memory_order_relaxed);
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kGateAlarmLockWaitMs));
  if (!lock.locked() || s_store == nullptr)
  {
    s_lock_drops.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  const bool bad = v.fragmented || mqtt_model::data_kind(v.topic_len, v.len, v.len, 0, cfg::kGateAlarmTopicMax,
                                                         cfg::kGateAlarmPayloadMax) != mqtt_model::DataKind::Data;
  const std::string_view topic = bad ? std::string_view() : std::string_view(v.topic, static_cast<size_t>(v.topic_len));
  s_store->put(topic, v.payload, bad ? 0 : static_cast<size_t>(v.len), v.retain, bad);
}

// Settings hook of load_broker(): the gateway prefix and the scenes switch of the same settings copy.
void stage_gate(const settings::Settings &s)
{
  std::snprintf(s_w->staged_prefix, sizeof s_w->staged_prefix, "%s", s.gate_alarm_pub_prefix);
  s_w->staged_scenes = s.gate_alarm_scenes;
}

// Forgets the subscriptions and the queued commands after the client stopped or disconnected (commands are never
// sent on a later connection): the generation moves on, so take_command drops what is still queued even when the
// lock is busy here (R-6); with the lock the outbox is emptied at once.
void forget_connection()
{
  s_w->subscribed = false;
  s_connected.store(false, std::memory_order_seq_cst);
  s_conn_gen.fetch_add(1, std::memory_order_seq_cst);
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kGateAlarmLockWaitMs));
  if (lock.locked())
  {
    s_outbox_drops.fetch_add(s_out_count, std::memory_order_relaxed);
    s_out_head = 0;
    s_out_count = 0;
  }
}

// Allocates the working state, the slot store and the outbox (PSRAM) and sets the data sink; without memory false,
// logged once per episode and shown on the dashboard (last_error NoMemory).  cluio task, client stopped.
bool open_work()
{
  const std::uint32_t mark = mem_steps::begin();
  void *mem = psram::allocate(sizeof(GateWork), "mqtt gate state", kTag);
  mqtt_slots::SlotStore *st = make_store();
  void *out = psram::allocate(board::kGateAlarm.command_queue * sizeof(OutboxEntry), "mqtt gate outbox", kTag);
  if (mem == nullptr || st == nullptr || out == nullptr)
  {
    psram::release(mem);
    free_store(st);
    psram::release(out);
    if (!mqtt_session::set_no_memory(true))
    {
      LOGE(kTag, "gateway state alloc failed (%u B): MQTT off", static_cast<unsigned>(sizeof(GateWork)));
    }
    return false;
  }
  GateWork *w = new (mem) GateWork{};
  OutboxEntry *ob = static_cast<OutboxEntry *>(out);
  for (uint8_t i = 0; i < board::kGateAlarm.command_queue; ++i)
  {
    new (&ob[i]) OutboxEntry{};
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kGateAlarmLockWaitMs));
  if (!lock.locked())
  {
    w->~GateWork();
    psram::release(w);
    free_store(st);
    psram::release(out);
    return false;
  }
  s_w = w;
  s_store = st;
  s_outbox = ob;
  s_out_head = 0;
  s_out_count = 0;
  mqtt::set_data_sink(&on_data);
  mqtt_session::set_no_memory(false);
  s_ready.store(true, std::memory_order_release);
  mqtt_session::load_ca(*w);
  mqtt_session::mark_settings_dirty();
  mem_steps::end("mqtt gate state", kTag, mark);
  LOGI(kTag, "gateway state allocated (%u B, %u slots at most)", static_cast<unsigned>(sizeof(GateWork)),
       static_cast<unsigned>(cfg::kGateAlarmSlots));
  return true;
}

// Frees the working state, the store and the outbox once MQTT is off and the client stopped; with the lock busy the
// next loop tries again.  cluio task.
void close_work()
{
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kGateAlarmLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  s_ready.store(false, std::memory_order_release);
  GateWork *w = s_w;
  s_w = nullptr;
  free_store(s_store);
  s_store = nullptr;
  psram::release(s_outbox);
  s_outbox = nullptr;
  s_out_count = 0;
  w->~GateWork();
  psram::release(w);
  mqtt_session::session_closed();
  LOGI(kTag, "gateway off, state freed");
}

// Empties the slot store for a new snapshot (prefix or scenes change): a fresh store replaces the old one under s_mu;
// without memory the old one is kept (its slots of the old prefix age out of use).
void reset_store()
{
  mqtt_slots::SlotStore *fresh = make_store();
  if (fresh == nullptr)
  {
    LOGW(kTag, "slot store not renewed: no memory");
    return;
  }
  mqtt_slots::SlotStore *old = nullptr;
  {
    rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kGateAlarmLockWaitMs));
    if (!lock.locked())
    {
      free_store(fresh);
      return;
    }
    old = s_store;
    s_store = fresh;
  }
  free_store(old);
}

// Subscribes (`on`) or unsubscribes every filter of `prefix` with `scenes`; true when the client took all of them.
bool set_filters(const char *prefix, bool scenes, bool on)
{
  char filter[cfg::kGateAlarmTopicMax + 1];
  bool ok = true;
  const std::size_t n = mqtt_model::gate_filter_count(scenes);
  for (std::size_t i = 0; i < n; ++i)
  {
    if (!mqtt_model::gate_filter(filter, sizeof filter, prefix, static_cast<mqtt_model::GateFilter>(i)))
    {
      ok = false;
      continue;
    }
    ok = (on ? mqtt::subscribe(filter, 1) : mqtt::unsubscribe(filter)) && ok;
  }
  return ok;
}

// Applies a prefix or scenes change and subscribes while connected (stage 4).
void sync_subscriptions(uint32_t now_ms)
{
  GateWork &w = *s_w;
  if (mqtt_model::gate_subscription_changed(w.sub_prefix, w.sub_scenes, w.staged_prefix, w.staged_scenes))
  {
    if (w.connected && w.subscribed && !set_filters(w.sub_prefix, w.sub_scenes, false))
    {
      LOGW(kTag, "old subscriptions not all removed");
    }
    LOGI(kTag, "prefix %s, scenes %s", w.staged_prefix[0] != '\0' ? w.staged_prefix : "(none)",
         w.staged_scenes ? "on" : "off");
    std::snprintf(w.sub_prefix, sizeof w.sub_prefix, "%s", w.staged_prefix);
    w.sub_scenes = w.staged_scenes;
    w.subscribed = false;
    w.next_sub_ms = now_ms;
    reset_store();
  }
  if (!w.connected || w.subscribed || w.sub_prefix[0] == '\0' || !ms_clock::reached(now_ms, w.next_sub_ms))
  {
    return;
  }
  if (!set_filters(w.sub_prefix, w.sub_scenes, true))
  {
    mqtt_session::note_error(w, mqtt_model::LastError::Subscribe, now_ms);
    w.next_sub_ms = now_ms + static_cast<uint32_t>(cfg::kMqttReconnectMs);
    return;
  }
  w.subscribed = true;
  s_snapshot_restarts.fetch_add(1, std::memory_order_relaxed);
  s_snapshot_restart.store(true, std::memory_order_release);
  LOGI(kTag, "subscribed under %s (%u filters)", w.sub_prefix,
       static_cast<unsigned>(mqtt_model::gate_filter_count(w.sub_scenes)));
}

// Connection events (stage 3); no data events arrive here with the data sink set.
void drain_events(uint32_t now_ms)
{
  mqtt::Event &ev = s_w->event;
  for (size_t n = 0; n < cfg::kMqttEventsPerLoop && mqtt::take(ev); ++n)
  {
    switch (ev.kind)
    {
    case mqtt::EventKind::Connected:
      mqtt_session::on_connected(*s_w, now_ms);
      s_w->subscribed = false;
      s_w->next_sub_ms = now_ms;
      s_connected.store(true, std::memory_order_release);
      break;
    case mqtt::EventKind::Disconnected:
      mqtt_session::on_disconnected(*s_w);
      forget_connection();
      break;
    case mqtt::EventKind::Error:
      mqtt_session::on_error(*s_w, ev, now_ms);
      break;
    case mqtt::EventKind::Data:
    case mqtt::EventKind::Oversize:
      break;
    }
  }
}

// Takes the oldest queued command of the current connection into s_w->sending (mqtt_model::outbox_take); commands
// of an earlier connection are dropped and counted on the way.  False when none waits or the lock is busy.
bool take_command()
{
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kGateAlarmLockWaitMs));
  if (!lock.locked() || s_outbox == nullptr)
  {
    return false;
  }
  const uint32_t gen = s_conn_gen.load(std::memory_order_seq_cst);
  for (;;)
  {
    const OutboxEntry &e = s_outbox[s_out_head];
    const mqtt_model::OutboxTake t = mqtt_model::outbox_take(s_out_count, e.gen, gen);
    if (t == mqtt_model::OutboxTake::None)
    {
      return false;
    }
    if (t == mqtt_model::OutboxTake::Send)
    {
      s_w->sending = e;
    }
    else
    {
      s_outbox_drops.fetch_add(1, std::memory_order_relaxed);
    }
    s_out_head = static_cast<uint8_t>((s_out_head + 1) % board::kGateAlarm.command_queue);
    --s_out_count;
    if (t == mqtt_model::OutboxTake::Send)
    {
      return true;
    }
  }
}

// Publishes the queued commands while connected (stage 5): QoS 1, no retain; a refused publish is counted.
void send_commands(uint32_t now_ms)
{
  uint32_t sent = 0;
  while (s_w->connected && take_command())
  {
    if (mqtt::publish(s_w->sending.topic, s_w->sending.payload, 1, false))
    {
      ++sent;
    }
    else
    {
      s_outbox_drops.fetch_add(1, std::memory_order_relaxed);
      ++s_w->status.publish_failed;
    }
  }
  if (sent > 0)
  {
    mqtt_session::count_sent(*s_w, now_ms, sent);
  }
}

// Logs each receive-path condition once per session (the counters stay on the dashboard).
void log_conditions(const mqtt_slots::SlotCounters &c, uint32_t lock_drops)
{
  if (c.oversize > 0 && !s_w->oversize_logged)
  {
    s_w->oversize_logged = true;
    LOGW(kTag, "message over %u B payload / %u B topic or split, dropped (counted)",
         static_cast<unsigned>(cfg::kGateAlarmPayloadMax), static_cast<unsigned>(cfg::kGateAlarmTopicMax));
  }
  if (c.full > 0 && !s_w->full_logged)
  {
    s_w->full_logged = true;
    LOGW(kTag, "every slot taken (%u), message of a new topic dropped (counted)",
         static_cast<unsigned>(cfg::kGateAlarmSlots));
  }
  if (lock_drops > 0 && !s_w->lock_logged)
  {
    s_w->lock_logged = true;
    LOGW(kTag, "slot store busy, message dropped (counted)");
  }
}

// Builds the status and the session snapshot and copies them for the readers (stage 6); skipped when a reader holds
// the lock (the next loop publishes again).
void publish_view(uint32_t now_ms)
{
  GateWork &w = *s_w;
  const uint32_t rx = s_rx.load(std::memory_order_relaxed);
  if (rx != w.rx_seen)
  {
    mqtt_session::count_received(w, now_ms, rx - w.rx_seen);
    w.rx_seen = rx;
  }
  MqttStatus &st = w.status;
  mqtt_session::fill_status(w, st, now_ms);
  mqtt_model::HealthInput h;
  h.enabled = st.enabled;
  h.settings_valid = st.settings_valid;
  h.connected = st.connected;
  h.tls_insecure = st.tls_insecure;
  h.flapping = st.flapping;
  h.publish_failed = st.publish_failed;
  h.recent_s = cfg::kMqttRecentS;
  st.level = mqtt_model::health_level(h);
  const uint32_t lock_drops = s_lock_drops.load(std::memory_order_relaxed);
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kGateAlarmLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  const mqtt_slots::SlotCounters c = s_store != nullptr ? s_store->counters() : mqtt_slots::SlotCounters{};
  w.view = st;
  GateSession &g = w.gate_view;
  g.enabled = st.enabled;
  g.configured = w.sub_prefix[0] != '\0';
  g.connected = w.connected;
  g.subscribed = w.subscribed;
  g.error = st.last_error;
  g.oversize = c.oversize;
  g.full = c.full;
  g.coalesced = c.coalesced;
  g.lock_drops = lock_drops;
  g.snapshot_restarts = s_snapshot_restarts.load(std::memory_order_relaxed);
  g.outbox_drops = s_outbox_drops.load(std::memory_order_relaxed);
  g.slots = static_cast<uint16_t>(s_store != nullptr ? s_store->slots() : 0);
  log_conditions(c, lock_drops);
}

} // namespace

namespace mqtt
{

// The lock and the settings listener (MQTT, network and gateway groups); the working state follows the switch (step).
void init()
{
  s_mu = xSemaphoreCreateMutexStatic(&s_mu_buf);
  mqtt_session::init(config_store::kChangedGateAlarm);
}

namespace
{

// The six stages of the header comment.
void step_session(uint32_t now_ms)
{
  if (s_w == nullptr &&
      (!mqtt_session::switched_on() || !mqtt_session::session_room(now_ms, kSessionBlockBytes) || !open_work()))
  {
    return;
  }
  supervisor::mark(supervisor::Task::CluIo, supervisor::Stage::CluIoMqtt);
  if (mqtt_session::take_settings_dirty() && mqtt_session::load_broker(*s_w, &stage_gate))
  {
    s_w->restart = true;
  }
  mqtt_session::drive_client(*s_w, now_ms, &forget_connection);
  drain_events(now_ms);
  sync_subscriptions(now_ms);
  send_commands(now_ms);
  publish_view(now_ms);
  if (!s_w->broker.enabled && !mqtt::running())
  {
    close_work();
  }
}

} // namespace

// One session step, then the notifier pass (every loop, also while MQTT is off; feature notify): the client
// counts as switched on while the working state holds an enabled broker.
void step(uint32_t now_ms)
{
  step_session(now_ms);
  if constexpr (board::kFeatures.notify)
  {
    notify_port::pass(s_w != nullptr && s_w->broker.enabled);
  }
}

} // namespace mqtt

// --- Public API (plugins.h) ---

// The published status; the idle status (off, low memory, no memory) without a working state or with the lock busy.
MqttStatus mqtt_status()
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return mqtt_session::idle_status();
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kGateAlarmLockWaitMs));
  return lock.locked() && s_w != nullptr ? s_w->view : MqttStatus{};
}

// Oldest unread slot into the caller's buffers.
bool gate_take(GateSlot &out)
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kGateAlarmLockWaitMs));
  if (!lock.locked() || s_store == nullptr)
  {
    return false;
  }
  mqtt_slots::SlotBuffer b{out.topic, sizeof out.topic, out.payload, sizeof out.payload};
  if (!s_store->take_into(b))
  {
    return false;
  }
  out.len = static_cast<uint16_t>(b.len);
  out.retained = b.retained;
  return true;
}

// Clears and returns the flag.
bool gate_take_snapshot_restart()
{
  return s_snapshot_restart.exchange(false, std::memory_order_acq_rel);
}

// The decision is mqtt_model::outbox_post_check; a refusal is counted.
GatePost gate_publish_post(const char *topic, const char *payload)
{
  const std::size_t tl = topic != nullptr ? std::strlen(topic) : 0;
  const std::size_t pl = payload != nullptr ? std::strlen(payload) : 0;
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kGateAlarmLockWaitMs));
  const bool ready = lock.locked() && s_outbox != nullptr;
  // The generation before the connection flag (forget_connection writes them in the other order, R-6).
  const uint32_t gen = s_conn_gen.load(std::memory_order_seq_cst);
  const mqtt_model::OutboxPost r =
      mqtt_model::outbox_post_check(tl, pl, cfg::kGateAlarmTopicMax, cfg::kGateAlarmCommandMax,
                                    ready && s_connected.load(std::memory_order_seq_cst), s_out_count,
                                    board::kGateAlarm.command_queue);
  if (r != mqtt_model::OutboxPost::Ok)
  {
    s_outbox_drops.fetch_add(1, std::memory_order_relaxed);
    return r == mqtt_model::OutboxPost::TooLong ? GatePost::Refused : GatePost::Retry;
  }
  OutboxEntry &e = s_outbox[(s_out_head + s_out_count) % board::kGateAlarm.command_queue];
  std::memcpy(e.topic, topic, tl + 1);
  if (pl > 0)
  {
    std::memcpy(e.payload, payload, pl);
  }
  e.payload[pl] = '\0';
  e.gen = gen;
  ++s_out_count;
  return GatePost::Ok;
}

// The published snapshot; defaults while off or busy.
GateSession gate_session()
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return GateSession{};
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kGateAlarmLockWaitMs));
  return lock.locked() && s_w != nullptr ? s_w->gate_view : GateSession{};
}

} // namespace plugins
