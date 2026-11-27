// MQTT plugin (docs/clu-plugins.md 12): one step of the cluio task.
//
// Stages of step():
//   1. settings, channel file and CA changes (flags from the listener and the HTTP handlers); a new
//      channel file is applied by its diff (lib/plugins/mqtt_model config_diff): unchanged channels keep their
//      state, changed, new and removed ones are reset and (un)subscribed; only the broker settings and
//      the CA restart the client,
//   2. client life cycle (lib/plugins/mqtt_model client_action; start and stop under their own stage),
//   3. events of the client (at most cfg::kMqttEventsPerLoop): connect -> "online", subscriptions,
//      outputs again; data -> decode (lib/plugins/mqtt_model decode_payload) -> the input channel; error ->
//      last error,
//   4. bindings from the port-outputs snapshot (copied only when its seq changed): the port that names
//      each channel (find_channel_port) and whether its kind and the channel type fit it; with the input mirror on
//      the snapshot is also copied when only an input state moved (port_inputs_seq), without binding again,
//   5. inputs: "no data" after the one "no data" time of the settings (mqtt_timeout_s, D-41), values to
//      grenton (post_port_input / post_port_value); a
//      paused input ignores its messages and never times out, its last value is still replayed after a
//      Lua load; the paused flag of a value port goes to grenton (not "no data", Z-178).  An input bound to
//      a 1-Wire sensor (ONEW_SENSOR) reports the sensor's connection like the bus plugin (lib/plugins/onewire_model
//      SensorLink): the timeout and a pause disconnect it, the next valid message connects it again; its
//      values carry the identity (hub SN, sensor SN = module SN) the object still needs,
//   6. outputs: publish on change while connected and Lua is loaded, plain or as JSON under the channel's
//      field path (format_output); a paused output publishes nothing and once on its resume; then the port mirror
//      and the kc868 temperatures (mqtt_mirror.cpp, docs/clu-plugins.md 12.7).  Every message is written to the
//      broker by this task within one send budget per loop (cfg::kMqttSendPerLoop, cfg::kMqttSendLoopMs; esp-mqtt's
//      own queue sent only one message per second, live test M01),
//   7. the listen session of the field picker (docs/clu-plugins.md 12.9): a request from the web page starts or
//      stops it; while it runs its topic filter is subscribed and every matching message is kept per topic,
//   8. the view for the web page and the dashboard; the last message of each input channel (cut to
//      cfg::kMqttLastPayloadBytes) goes with it for the field picker.
//
// Memory (operator 2026-10-13): the working state s_w and the snapshot copy exist only while MQTT is
// switched on (open_work / close_work); a channel file change takes a Reconfig block only for that step.  Before the
// working state is allocated, the internal free RAM must reach the board's start threshold and the largest block the
// largest block of the session (Z-742, lib/plugins/mqtt_model session_memory); otherwise the plugin stays without a
// session, shows last_error low_memory and checks again every cfg::kMqttReconnectMs; a check never runs while a web
// request is in flight (core/mem_busy).
//
// Thread safety: s_w (PSRAM) belongs to the cluio task except s_w->view, s_w->views, s_w->view_msg, s_w->issues,
// the listen store and the listen request, which are copied (or written by the handler) under s_view_mu (bounded
// wait); s_w itself is set and cleared
// under s_view_mu, so a handler checks it for nullptr after taking the lock.  The broker session (settings
// listener, client life cycle, counters) is mqtt_session.cpp; its Session is the base of Work.

#include "plugins/mqtt/mqtt_plugin.h"

#include <Arduino.h>
#include <esp_heap_caps.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "plugins/mqtt/mqtt_client.h"
#include "plugins/mqtt/mqtt_mirror.h"
#include "notify/notify_port.h"
#include "plugins/mqtt/mqtt_session.h"
#include "core/config_store.h"
#include "core/heap_timing.h"
#include "core/log.h"
#include "core/mem_busy.h"
#include "core/mem_steps.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "grenton/grenton.h"
#include "button_timing.h"
#include "hub_sensors.h"
#include "mqtt_gesture.h"
#include "mqtt_port_step.h"
#include "mqtt_inspect.h"
#include "mqtt_text.h"
#include "mqtt_topics_state.h"
#include "net_text.h"
#include "plugin_text.h"
#include "net/net.h"
#include "sensor_link.h"
#include "status_hold.h"
#include "ms_clock.h"

namespace plugins
{
namespace
{

namespace devices = grenton::devices;
using mqtt_model::Dir;
using mqtt_model::PortRole;

constexpr const char *kTag = "mqtt";

// The output payload buffer holds the longest payload the field path limit allows.
static_assert(mqtt_model::out_payload_max(cfg::kMqttFieldMax) <= mqtt_model::kOutPayloadMax,
              "output payload buffer too small for kMqttFieldMax");

// Delivery goal of the send budget (live test M01): a change leaves within 100 ms (the next loop) and the 21 mirror
// messages of the test installation within 1 s.
static_assert(cfg::kCluIoPeriodMs <= 100, "a change must leave within 100 ms");
static_assert(mqtt_model::burst_loops(21, cfg::kMqttSendPerLoop) * cfg::kCluIoPeriodMs <= 1000,
              "21 messages must leave within 1 s");
// A listen topic fits a store entry and a kept message never exceeds a received one.
static_assert(cfg::kMqttTopicMax <= mqtt_model::kTopicCap, "listen entry too small for kMqttTopicMax");
static_assert(cfg::kMqttLastPayloadBytes <= cfg::kMqttPayloadMax, "kept message larger than a received one");

// Gesture times sit inside their button_timing bands on both binary input classes (DIN and SmartPanel button), with
// at least one 100 ms timer step to spare, so a loop period never moves a gesture to the neighbouring event.
using grenton::button_timing::kDinParams;
using grenton::button_timing::kLongPressAboveMs;
using grenton::button_timing::kPanelButtonParams;
using grenton::button_timing::kTimerStepMs;
static_assert(kPanelButtonParams.short_press_min_ms > cfg::kMqttGestureClickMs + kTimerStepMs &&
                  kDinParams.short_press_min_ms >= kPanelButtonParams.short_press_min_ms,
              "click must stay an OnClick on a DIN and a SmartPanel button");
static_assert(cfg::kMqttGestureShortMs >= kDinParams.short_press_min_ms + kTimerStepMs &&
                  kLongPressAboveMs >= cfg::kMqttGestureShortMs + kTimerStepMs,
              "short must stay an OnShortPress");
static_assert(cfg::kMqttGestureLongMs >= kLongPressAboveMs + 2 * kTimerStepMs, "long must be an OnLongPress");
static_assert(cfg::kMqttGestureHoldMaxS >= 1, "hold needs at least one second");
static_assert(mqtt_model::kReleaseCap >= cfg::kMqttMaxChannels, "one owed release per channel must fit");
static_assert(mqtt_model::kGestureQueueCap >= cfg::kMqttGestureQueue, "gesture queue deeper than GestureRun holds");
// Press times of the gestures (lib/plugins/mqtt_model mqtt_gesture.h).
constexpr mqtt_model::GestureConfig kGestureConfig{
    mqtt_model::GestureTimes{cfg::kMqttGestureClickMs, cfg::kMqttGestureShortMs, cfg::kMqttGestureLongMs},
    cfg::kMqttGestureQueue};

// Run-time state of one channel (cluio task).
struct ChanRt
{
  bool linked = false;             // a module port names the channel ("podpięty?"), fitting or not
  uint32_t link_sn = 0;            // that port: module SN and port id (catalogue literal)
  const char *link_port = "";
  devices::ValueKind vkind = devices::ValueKind::None; // value kind of that port
  bool bound = false;              // linked and the port fits the direction and the type
  uint32_t sn = 0;
  uint8_t position = 0;            // port position in the type's port list
  uint8_t din_number = 0;          // BinaryIn: DIN number within its class
  const char *port = "";           // catalogue literal
  PortRole role = PortRole::None;
  mqtt_model::Range range{};       // NumberIn: range of the port (value_info)
  char topic[cfg::kMqttTopicMax + 1] = {};      // topic in effect
  char subscribed[cfg::kMqttTopicMax + 1] = {}; // topic subscribed with the current connection
  mqtt_model::InputState input;
  mqtt_model::Delivery delivery;
  mqtt_model::GestureRun gesture;  // BinaryIn: press gesture being played and its queue (cluio task)
  bool no_data_pending = false;    // NumberIn: the "no data" event waits for room in the queue
  bool sensor = false;             // NumberIn bound to the temperature port of a ONE_WIRE sensor module
  uint32_t hub = 0;                // sensor: SN of its hub module (HubSerialNumber)
  onewire_model::SensorLink link;  // sensor: connection reports of its object
  bool lost_pending = false;       // sensor: the "no data" event carries the disconnect report
  bool pause_seen = false;         // NumberIn: paused flag of the port in the snapshot copy (or as last posted)
  bool error_logged = false;       // a rejected payload was logged; cleared by the next valid one
  mqtt_model::OutputState output;
  char value[mqtt_model::kOutTextMax + 1] = {};
  uint32_t value_ms = 0;
  uint32_t errors = 0;
  mqtt_model::DecodeError last_error = mqtt_model::DecodeError::Ok;
  bool rejected = false;           // input: the last message was rejected (cleared by the next valid one)
  BindingIssue issue = BindingIssue::None;
  // Input: the last message received (valid or not, cut to cfg::kMqttLastPayloadBytes) for the field picker.
  char msg[cfg::kMqttLastPayloadBytes + 1] = {};
  uint16_t msg_len = 0;
  bool has_msg = false;
  bool msg_truncated = false;
  bool msg_dirty = true;           // msg differs from the published copy (view_msg)
  uint32_t msg_ms = 0;
};

// Listen session of the field picker (cluio task; the store is written under s_view_mu).
struct Listen
{
  bool active = false;
  bool subscribed = false;         // the filter is subscribed with the current connection (or shared, below)
  bool own_sub = false;            // the session subscribed the filter itself (no input channel has it)
  uint32_t start_ms = 0;
  uint32_t duration_ms = 0;
  char filter[cfg::kMqttTopicMax + 1] = {};
  bool no_memory = false;          // the last start found no memory for the store
  uint32_t retry_ms = 0;           // a refused subscription is tried again from this time
  void *mem = nullptr;             // entries and payload pool of the store (PSRAM first), only while active
  mqtt_model::ListenStore store;
  bool has_next = false;           // a request taken from the web page waits to be applied (cluio only)
  MqttListenRequest next;
};

// A configuration change being applied (apply_config): allocated (PSRAM first) only for that step and
// freed right after (operator 2026-10-13: next_cfg only during a reconfigure).
struct Reconfig
{
  mqtt_model::Config next_cfg;     // a configuration saved from the web page, being applied
  mqtt_model::ConfigDiff diff;     // its diff against Work::cfg
  ChanRt prev[cfg::kMqttMaxChannels]; // channel states before the change (moved by id)
};

// Whole working state, allocated (PSRAM first) only while MQTT is on and freed when it is switched off;
// the snapshot copy is a separate block.  The broker session part (broker settings, CA, connection, counters, status,
// event) is the Session base (mqtt_session.h).
struct Work : mqtt_session::Session
{
  mqtt_model::Config cfg;
  BoardConfigState cfg_state = BoardConfigState::Missing;
  ChanRt ch[cfg::kMqttMaxChannels];
  char payload[mqtt_model::kOutPayloadMax + 1] = {}; // output payload being built (not on the cluio stack)
  bool force_outputs = false;      // publish every bound output again
  bool resubscribe = false;
  bool lua_loaded = false;
  mqtt_model::ReleaseList releases; // gesture releases a settings reload owes (cluio task)
  uint32_t lua_loads = 0;          // grenton load counter seen last (a fast reload keeps lua_loaded true)
  uint32_t last_decode_ms = 0;     // time of the last rejected payload
  uint32_t last_publish_failed_ms = 0; // time of the last refused publish
  Listen listen;
  bool listen_req_pending = false; // a request of the web page waits (written by the handler under s_view_mu)
  MqttListenRequest listen_req;
  BindingIssues issues;
  uint32_t last_seq = 0xFFFFFFFFu;
  uint32_t last_in_seq = 0xFFFFFFFFu; // port_inputs_seq of the snapshot copy (input mirror)
  bool settings_rebind = false;    // broker settings taken: bind again, default topics follow the prefix
  bool off_hold_logged = false;    // "plugin off, state kept" logged for this off period (cleared when on again)
  // Published copies (under s_view_mu).
  MqttStatus view;
  MqttChannelView views[cfg::kMqttMaxChannels];
  char view_msg[cfg::kMqttMaxChannels][cfg::kMqttLastPayloadBytes + 1] = {};
  uint8_t view_count = 0;
  BindingIssues view_issues;
};

// Working state and snapshot copy while MQTT is on (nullptr while off).  Set and cleared by the cluio
// task under s_view_mu, so a handler that holds the lock sees either a whole state or nullptr.
Work *s_w = nullptr;
grenton::PortOutputsSnapshot *s_snap = nullptr;
StaticSemaphore_t s_view_mu_buf;
SemaphoreHandle_t s_view_mu = nullptr;
std::atomic<bool> s_ready{false};

using plugins::copy_text;

// Reads the broker settings into the session; the mirror takes its switches from the same copy, and the channels are
// bound again (their default topics carry the prefix).  True when the client must restart.  cluio task.
bool load_broker()
{
  s_w->settings_rebind = true;
  return mqtt_session::load_broker(*s_w, &mqtt_mirror::configure);
}

// Lua state read from the grenton status: loaded flag and load counter (Snapshot::lua_loads).
struct LuaNow
{
  bool loaded = false;
  uint32_t loads = 0;
};

// Lua loaded and the load counter according to the grenton status; a status read that timed out keeps the last value
// (Z-152). A function of its own so the grenton::Snapshot copy is off the stack again before the rest of step() runs
// (frame of step() under 1 KB, Z-189; noinline keeps the frames apart).  cluio task, MQTT work state allocated.
[[gnu::noinline]] LuaNow lua_loaded_now()
{
  const grenton::Snapshot gst = grenton::status();
  return LuaNow{status_hold::pick(gst.read_ok, gst.lua_loaded, s_w->lua_loaded),
                status_hold::pick(gst.read_ok, gst.lua_loads, s_w->lua_loads)};
}

// Records a client error for the dashboard (mqtt_session::note_error).
void note_error(mqtt_model::LastError e, uint32_t now_ms)
{
  mqtt_session::note_error(*s_w, e, now_ms);
}

// Counts `n` published messages (mqtt_session::count_sent).
void count_sent(uint32_t now_ms, uint32_t n)
{
  mqtt_session::count_sent(*s_w, now_ms, n);
}

// Counts one received message (mqtt_session::count_received).
void count_received(uint32_t now_ms)
{
  mqtt_session::count_received(*s_w, now_ms);
}

// --- Stage 1: changes ---

// Unsubscribes the topics of the old channels whose state is not kept (removed or changed), unless a
// kept channel uses the same topic.  Without a connection there is nothing to unsubscribe.  Called
// before the states move (s_w->ch still in the old order).
void drop_subscriptions(const mqtt_model::Config &old, const Reconfig &r)
{
  for (uint8_t j = 0; j < old.count; ++j)
  {
    const char *topic = s_w->ch[j].subscribed;
    if (r.diff.kept[j] || topic[0] == '\0' || !s_w->connected)
    {
      continue;
    }
    // The listen session's own subscription to the same filter keeps the topic too.
    bool shared = s_w->listen.subscribed && std::strcmp(s_w->listen.filter, topic) == 0;
    for (uint8_t k = 0; k < old.count && !shared; ++k)
    {
      shared = r.diff.kept[k] && std::strcmp(s_w->ch[k].subscribed, topic) == 0;
    }
    // A refused unsubscribe leaves a subscription no channel takes: its messages are ignored by
    // route_data(), and it ends with the next client restart.
    if (!shared && !mqtt::unsubscribe(topic))
    {
      LOGW(kTag, "%s: unsubscribe refused", old.ch[j].id);
    }
  }
}

// A changed channel `i` of r.next_cfg starts from scratch, but the sensor object it fed keeps its
// connection: the link, the bound port and the last value move over, and a delivering sensor gets a whole
// new timeout window, so the new settings still end the data (and report it) when the messages stop.
// Called while s_w->cfg is still the old configuration and r.prev holds the old states.
void carry_sensor(const Reconfig &r, uint8_t i, uint32_t now_ms)
{
  const int from = mqtt_model::find_channel(s_w->cfg, r.next_cfg.ch[i].id);
  if (from < 0 || !r.prev[from].sensor)
  {
    return;
  }
  const ChanRt &was = r.prev[from];
  ChanRt &c = s_w->ch[i];
  c.link = was.link;
  c.sensor = was.sensor;
  c.bound = was.bound;
  c.sn = was.sn;
  c.position = was.position;
  c.delivery = was.delivery;
  c.lost_pending = was.lost_pending;
  c.no_data_pending = was.no_data_pending;
  if (c.link.alive)
  {
    mqtt_model::input_received(c.input, now_ms);
  }
}

// A changed channel `i` of r.next_cfg keeps the last message of its old state when its own topic stayed the same
// (a new field path chosen in the field picker must not empty the tree it was chosen from).  Called while s_w->cfg
// is still the old configuration and r.prev holds the old states.
void carry_message(const Reconfig &r, uint8_t i)
{
  const int from = mqtt_model::find_channel(s_w->cfg, r.next_cfg.ch[i].id);
  if (from < 0 || !r.prev[from].has_msg || std::strcmp(s_w->cfg.ch[from].topic, r.next_cfg.ch[i].topic) != 0)
  {
    return;
  }
  const ChanRt &was = r.prev[from];
  ChanRt &c = s_w->ch[i];
  std::memcpy(c.msg, was.msg, sizeof c.msg);
  c.msg_len = was.msg_len;
  c.has_msg = true;
  c.msg_truncated = was.msg_truncated;
  c.msg_ms = was.msg_ms;
}

// Settings reload: a binary port whose gesture holds a press, or which sits at level 1 while its channel is rebuilt or
// removed (`kept` by old index false), owes its release, kept in Work::releases until the port input queue takes it
// (step_inputs), so no port stays pressed; every gesture is dropped.  cluio task.
void release_held_ports(const bool *kept)
{
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    ChanRt &c = s_w->ch[i];
    if (c.bound && c.role == PortRole::BinaryIn &&
        mqtt_model::owes_release(mqtt_model::held_press(c.gesture), mqtt_model::level_high(c.delivery), kept[i]))
    {
      // The list fills only when releases of several reloads or binding changes stay refused by a full input queue;
      // that port then stays pressed, so it is logged.
      if (!mqtt_model::release_add(s_w->releases, c.sn, c.din_number))
      {
        LOGW(kTag, "%s: release list full, port %lu/%u not released", s_w->cfg.ch[i].id,
             static_cast<unsigned long>(c.sn), static_cast<unsigned>(c.din_number));
      }
      mqtt_model::delivery_mark(c.delivery, 0.0);
    }
    mqtt_model::gesture_cancel(c.gesture);
  }
}

// Posts an owed release of input `port` of module `sn` (mqtt_model::ReleasePost); false when the queue is full.
bool post_release(uint32_t sn, uint8_t port)
{
  return grenton::post_port_input(grenton::PortInputEvent{sn, port, false, 1});
}

// Applies r.next_cfg by its diff against s_w->cfg: kept channels move their state to their new
// index (a resumed one restarts its timeout window or publishes once), the others start from scratch;
// then every channel is bound again and the subscriptions brought in line.  The client keeps running.
void apply_config(Reconfig &r, uint32_t now_ms)
{
  mqtt_model::config_diff(s_w->cfg, r.next_cfg, r.diff);
  release_held_ports(r.diff.kept);
  drop_subscriptions(s_w->cfg, r);
  for (std::size_t i = 0; i < cfg::kMqttMaxChannels; ++i)
  {
    r.prev[i] = s_w->ch[i];
    s_w->ch[i] = ChanRt{};
  }
  uint8_t reset = 0;
  for (uint8_t i = 0; i < r.next_cfg.count && i < cfg::kMqttMaxChannels; ++i)
  {
    const mqtt_model::ChannelPlan &plan = r.diff.plan[i];
    if (plan.change != mqtt_model::ChannelChange::Same && plan.change != mqtt_model::ChannelChange::Meta)
    {
      ++reset;
      carry_sensor(r, i, now_ms);
      carry_message(r, i);
      continue;
    }
    ChanRt &c = s_w->ch[i];
    c = r.prev[plan.from];
    if (plan.paused && c.sensor && mqtt_model::sensor_pause(c.link).disconnect)
    {
      // A paused sensor input is lost for its object (OnDisconnect, Status 0), like a sensor the bus stops
      // answering; the next valid message after the resume connects it again.
      c.no_data_pending = true;
      c.lost_pending = true;
      mqtt_model::delivery_skip(c.delivery);
    }
    if (plan.resumed && r.next_cfg.ch[i].dir == Dir::In)
    {
      mqtt_model::input_resume(c.input, now_ms);
    }
    else if (plan.resumed)
    {
      mqtt_model::output_resume(c.output);
    }
  }
  s_w->cfg = r.next_cfg;
  // Every channel may have moved: the published copies of the last messages follow the new order.
  for (ChanRt &c : s_w->ch)
  {
    c.msg_dirty = true;
  }
  s_w->last_seq = 0xFFFFFFFFu; // bind again from the next snapshot copy
  s_w->resubscribe = true;
  LOGI(kTag, "channel configuration applied: %u channels, %u kept, %u new or changed, %u removed or changed",
       static_cast<unsigned>(s_w->cfg.count), static_cast<unsigned>(r.diff.kept_count),
       static_cast<unsigned>(reset), static_cast<unsigned>(r.diff.removed));
}

// Takes a configuration saved from the web page into a Reconfig block allocated only for this step and
// applies it.  Without memory (logged) or with the hand-off mutex busy the flag stays up and the next
// loop tries again.
void take_pending(uint32_t now_ms)
{
  if (!mqtt::config_pending())
  {
    return;
  }
  void *mem = psram::allocate(sizeof(Reconfig), "mqtt reconfigure", kTag);
  if (mem == nullptr)
  {
    note_error(mqtt_model::LastError::NoMemory, now_ms);
    return;
  }
  Reconfig *r = new (mem) Reconfig{};
  if (mqtt::take_pending_config(r->next_cfg))
  {
    s_w->cfg_state = BoardConfigState::Loaded;
    apply_config(*r, now_ms);
  }
  r->~Reconfig();
  psram::release(r);
}

void stop_client_marked();

// Takes the settings, channel file and CA changes; a changed connection parameter and the CA restart
// the client, the "no data" time and a channel file (applied by its diff, apply_config) never do.  A running
// client is stopped before the CA buffer is rewritten: it was started with a pointer to that buffer and may
// reconnect with it at any time.
void take_changes(uint32_t now_ms)
{
  if (mqtt_session::take_settings_dirty() && load_broker())
  {
    s_w->restart = true;
  }
  take_pending(now_ms);
  if (mqtt::take_ca_change())
  {
    if (mqtt::running())
    {
      stop_client_marked();
    }
    mqtt_session::load_ca(*s_w);
    // The CA is a connection parameter itself: restart whatever load_broker() found.
    load_broker();
    s_w->restart = true;
  }
}

// --- Stage 2: client life cycle ---

// Forgets the subscriptions of the channels and the listen session after the client stopped.
void forget_subscriptions()
{
  for (ChanRt &c : s_w->ch)
  {
    c.subscribed[0] = '\0';
  }
  s_w->listen.subscribed = false;
}

// Stops the client under the watchdog stage of the client calls and forgets the subscriptions.  cluio task.
void stop_client_marked()
{
  mqtt_session::stop_marked(*s_w, &forget_subscriptions);
}

// Decides and performs the next life-cycle step (mqtt_session::drive_client).
void drive_client(uint32_t now_ms)
{
  mqtt_session::drive_client(*s_w, now_ms, &forget_subscriptions);
}

// --- Listen session (field picker) ---

// True when an input channel is subscribed to exactly the listen filter now (then the session shares that
// subscription and never unsubscribes it).
bool listen_filter_shared()
{
  const char *subs[cfg::kMqttMaxChannels];
  for (std::size_t i = 0; i < cfg::kMqttMaxChannels; ++i)
  {
    subs[i] = s_w->ch[i].subscribed;
  }
  return !mqtt_model::listen_needs_subscription(s_w->listen.filter, subs, cfg::kMqttMaxChannels);
}

// Ends the running session: drops its own subscription (once; unless a channel took the same filter since), then
// detaches the store under s_view_mu and frees it.  false = the lock was busy (the next loop finishes the end).
bool listen_end()
{
  Listen &l = s_w->listen;
  if (l.subscribed && l.own_sub && s_w->connected && !listen_filter_shared() && !mqtt::unsubscribe(l.filter))
  {
    LOGW(kTag, "listen: unsubscribe refused");
  }
  l.subscribed = false;
  void *mem = nullptr;
  {
    rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
    if (!lock.locked())
    {
      return false;
    }
    mem = l.mem;
    l.mem = nullptr;
    l.store = mqtt_model::ListenStore{};
    l.active = false;
  }
  psram::release(mem);
  LOGI(kTag, "listen: ended");
  return true;
}

// Starts a session for request `req`: the store (entries and payload pool, PSRAM first) is allocated for it and
// published under s_view_mu; the filter is subscribed by listen_subscribe().  false = the lock was busy (memory
// given back, the next loop tries again).  Without memory the request is done and the head says so.
bool listen_begin(const MqttListenRequest &req, uint32_t now_ms)
{
  Listen &l = s_w->listen;
  constexpr std::size_t kEntries = cfg::kMqttListenTopics * sizeof(mqtt_model::ListenEntry);
  constexpr std::size_t kPool = cfg::kMqttListenTopics * (cfg::kMqttLastPayloadBytes + 1);
  void *mem = kEntries == 0 ? nullptr : psram::allocate(kEntries + kPool, "mqtt listen", kTag);
  l.no_memory = mem == nullptr;
  if (mem == nullptr)
  {
    LOGW(kTag, "listen: no memory for %u topics", static_cast<unsigned>(cfg::kMqttListenTopics));
    return true;
  }
  auto *entries = static_cast<mqtt_model::ListenEntry *>(mem);
  for (std::size_t i = 0; i < cfg::kMqttListenTopics; ++i)
  {
    new (&entries[i]) mqtt_model::ListenEntry();
  }
  char *pool = static_cast<char *>(mem) + kEntries;
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  if (!lock.locked())
  {
    psram::release(mem);
    return false;
  }
  mqtt_model::listen_store_init(l.store, entries, static_cast<uint8_t>(cfg::kMqttListenTopics), pool,
                                static_cast<uint16_t>(cfg::kMqttLastPayloadBytes));
  l.mem = mem;
  copy_text(l.filter, sizeof l.filter, req.filter);
  l.start_ms = now_ms;
  l.duration_ms = static_cast<uint32_t>(req.duration_s) * 1000u;
  l.subscribed = false;
  l.own_sub = false;
  l.retry_ms = now_ms;
  l.active = true;
  LOGI(kTag, "listen: %s for %u s", l.filter, static_cast<unsigned>(req.duration_s));
  return true;
}

// Subscribes the filter of the running session once per connection, unless an input channel already has the same
// subscription; a refused call is tried again after cfg::kMqttListenRetryMs.
void listen_subscribe(uint32_t now_ms)
{
  Listen &l = s_w->listen;
  if (!l.active || l.subscribed || !s_w->connected || !ms_clock::reached(now_ms, l.retry_ms))
  {
    return;
  }
  l.own_sub = !listen_filter_shared();
  if (!l.own_sub || mqtt::subscribe(l.filter, mqtt_model::kQos))
  {
    l.subscribed = true;
    return;
  }
  l.retry_ms = now_ms + cfg::kMqttListenRetryMs;
}

// Takes a request of the web page (under s_view_mu; busy = the next loop) into the cluio-owned `next`.
void listen_take_request()
{
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  if (!lock.locked() || !s_w->listen_req_pending)
  {
    return;
  }
  s_w->listen.next = s_w->listen_req;
  s_w->listen.has_next = true;
  s_w->listen_req_pending = false;
}

// Stage of the listen session: a request ends the running session and starts the new one (one session at a time);
// a session ends when its time is over; the filter is subscribed while connected.
void step_listen(uint32_t now_ms)
{
  Listen &l = s_w->listen;
  listen_take_request();
  if (l.has_next)
  {
    if (l.active && !listen_end())
    {
      return;
    }
    if (l.next.start && !listen_begin(l.next, now_ms))
    {
      return;
    }
    l.has_next = false;
  }
  if (l.active && mqtt_model::listen_remaining_s(l.start_ms, l.duration_ms, now_ms) == 0)
  {
    listen_end();
  }
  listen_subscribe(now_ms);
}

// Keeps a received message for the running session when its topic matches the filter.  The store is written under
// s_view_mu; when a reader holds it longer than cfg::kMqttViewLockWaitMs this message is not kept (the next one on
// the topic replaces it anyway).
void listen_feed(const mqtt::Event &ev, uint32_t now_ms)
{
  Listen &l = s_w->listen;
  if (!l.active || !mqtt_model::topic_matches(l.filter, ev.topic))
  {
    return;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  if (lock.locked())
  {
    mqtt_model::listen_put(l.store, ev.topic, ev.data, ev.data_len, now_ms);
  }
}

// --- Stage 3: events ---

// Keeps the message of `ev` as the last message of input channel `c` for the field picker (cut to
// cfg::kMqttLastPayloadBytes; nothing on a board that keeps none).
void keep_message(ChanRt &c, const mqtt::Event &ev, uint32_t now_ms)
{
  if constexpr (cfg::kMqttLastPayloadBytes == 0)
  {
    return;
  }
  const mqtt_model::MessageCopy copy = mqtt_model::copy_message(ev.data, ev.data_len, c.msg, sizeof c.msg);
  c.msg_len = copy.len;
  c.msg_truncated = copy.truncated;
  c.has_msg = true;
  c.msg_ms = now_ms;
  c.msg_dirty = true;
}

// Counts payload error `err` of input channel `c` for the channel and the dashboard; logged once until a valid one.
void reject_payload(ChanRt &c, const mqtt_model::Channel &def, mqtt_model::DecodeError err, uint32_t now_ms)
{
  ++c.errors;
  c.last_error = err;
  c.rejected = true;
  ++s_w->status.decode_errors;
  s_w->status.last_decode_error = err;
  s_w->last_decode_ms = now_ms;
  if (!c.error_logged)
  {
    LOGW(kTag, "%s: payload rejected (%s)", def.id, mqtt_model::decode_error_name(err));
    c.error_logged = true;
  }
}

// Input channel `c` takes a payload: kept as its last message, decoded by the bound port (an unbound one by its
// type), kept as the last value, and for a bound channel the value waits for delivery to the port; a gesture of a
// bound binary input starts or queues (a full queue counts as gesture_busy) and a level cancels a running gesture.
void take_payload(ChanRt &c, const mqtt_model::Channel &def, const mqtt::Event &ev, uint32_t now_ms)
{
  keep_message(c, ev, now_ms);
  const mqtt_model::Target target = mqtt_model::gesture_target(def, c.bound, c.role == PortRole::BinaryIn);
  // A gesture target takes the longest hold as the range maximum (mqtt_payload.h).
  const mqtt_model::Range range = target == mqtt_model::Target::BinaryGesture
                                      ? mqtt_model::Range{0, static_cast<double>(cfg::kMqttGestureHoldMaxS)}
                                      : mqtt_model::input_range(c.bound, c.range);
  mqtt_model::InputMessage m;
  m.target = target;
  m.drives_port = mqtt_model::input_takes_message(def, c.bound);
  m.err = mqtt_model::decode_payload(ev.data, ev.data_len, def.field, target, range, cfg::kMqttPayloadMax,
                                     psram::json(), m.d);
  const mqtt_model::MessageTake take = mqtt_model::take_message(m, c.gesture, kGestureConfig);
  if (take == mqtt_model::MessageTake::Rejected)
  {
    reject_payload(c, def, m.err, now_ms);
    return;
  }
  const mqtt_model::Decoded &d = m.d;
  const bool drives_port = m.drives_port;
  c.error_logged = false;
  c.rejected = false;
  mqtt_model::input_received(c.input, now_ms);
  c.value_ms = now_ms;
  // Every input shows its last value; only a bound one hands it to its module port.
  if (take == mqtt_model::MessageTake::Gesture)
  {
    // The gesture was taken above; its edges are posted by deliver_gesture().
    mqtt_model::format_gesture(d.gesture, d.hold_s, c.value, sizeof c.value);
    return;
  }
  if (take == mqtt_model::MessageTake::Level)
  {
    // take_message() cancelled a running gesture; the level sets the port itself.
    mqtt_model::format_binary(d.binary, c.value, sizeof c.value);
    if (drives_port)
    {
      mqtt_model::delivery_offer(c.delivery, d.binary ? 1.0 : 0.0);
    }
  }
  else
  {
    mqtt_model::format_number(d.number, c.value, sizeof c.value);
    if (drives_port)
    {
      mqtt_model::delivery_offer(c.delivery, d.number);
    }
  }
}

// A message goes to every input channel, not paused, bound or not, whose subscription topic it is.
void route_data(const mqtt::Event &ev, uint32_t now_ms)
{
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    ChanRt &c = s_w->ch[i];
    const char *topic = mqtt_model::subscription_topic(s_w->cfg.ch[i], c.bound, c.topic);
    if (topic[0] != '\0' && std::strcmp(topic, ev.topic) == 0)
    {
      take_payload(c, s_w->cfg.ch[i], ev, now_ms);
    }
  }
}

// The broker connection ended: every running gesture releases its input at once (no stuck press); the release is posted
// by deliver_gesture() in the next input step.
void abort_gestures()
{
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    mqtt_model::gesture_abort(s_w->ch[i].gesture);
  }
}

// After a connection: "online" (retained) on the status topic, subscriptions and every output again.
void on_connected(uint32_t now_ms)
{
  mqtt_session::on_connected(*s_w, now_ms);
  s_w->resubscribe = true;
  s_w->force_outputs = true;
  mqtt_mirror::on_connected();
}

// Handles at most cfg::kMqttEventsPerLoop events.
void drain_events(uint32_t now_ms)
{
  mqtt::Event *const s_event = &s_w->event;
  for (size_t n = 0; n < cfg::kMqttEventsPerLoop && mqtt::take(*s_event); ++n)
  {
    switch (s_event->kind)
    {
    case mqtt::EventKind::Connected:
      on_connected(now_ms);
      break;
    case mqtt::EventKind::Disconnected:
      mqtt_session::on_disconnected(*s_w);
      abort_gestures();
      forget_subscriptions();
      break;
    case mqtt::EventKind::Data:
      count_received(now_ms);
      route_data(*s_event, now_ms);
      listen_feed(*s_event, now_ms);
      break;
    case mqtt::EventKind::Oversize:
      count_received(now_ms);
      ++s_w->status.decode_errors;
      s_w->status.last_decode_error = mqtt_model::DecodeError::TooLong;
      s_w->last_decode_ms = now_ms;
      break;
    case mqtt::EventKind::Error:
      mqtt_session::on_error(*s_w, *s_event, now_ms);
      break;
    }
  }
}

// --- Stage 4: bindings ---

// Topic in effect of channel `c` (definition `def`) bound to port `port_id` of module `sn`: its own topic, or the
// default of the port.  Returns false when it does not fit cfg::kMqttTopicMax.  cluio task.
bool bind_topic(ChanRt &c, const mqtt_model::Channel &def, uint32_t sn, const char *port_id)
{
  if (def.topic[0] != '\0')
  {
    return copy_text(c.topic, sizeof c.topic, def.topic);
  }
  return mqtt_model::port_topic(c.topic, sizeof c.topic, s_w->broker.prefix, sn, port_id, def.dir == Dir::Out);
}

// Another sensor object for channel `c`: it starts disconnected and without the identity; a delivering channel hands
// its last value over with both.  cluio task.
void restart_sensor(ChanRt &c)
{
  onewire_model::sensor_reset(c.link);
  if (onewire_model::sensor_replay(c.link))
  {
    mqtt_model::delivery_replay(c.delivery);
  }
}

// Binds channel `i` to the port that names it ("mqtt/<id>") in the snapshot copy (lib/plugins/mqtt_model
// find_channel_port): the link for the page, then, when the port fits the direction and the channel type
// (binding_issue), the role, range, DIN number and the topic in effect (own topic, or the default of the
// port).  Unbound when no port names it, it does not fit or the default topic does not fit
// cfg::kMqttTopicMax.
void bind_port(uint8_t i)
{
  ChanRt &c = s_w->ch[i];
  const mqtt_model::Channel &def = s_w->cfg.ch[i];
  const bool was_sensor = c.bound && c.sensor;
  const uint32_t was_sn = c.sn;
  const uint8_t was_position = c.position;
  c.bound = false;
  c.sensor = false;
  c.linked = false;
  c.link_port = "";
  c.issue = BindingIssue::None;
  c.topic[0] = '\0';
  const mqtt_model::PortLink link = mqtt_model::find_channel_port(s_snap->modules, s_snap->count, def.id);
  devices::PortView port;
  if (!link.found || !devices::port_at(s_snap->modules[link.module].type, link.position, port))
  {
    return;
  }
  const devices::OutputModule &mod = s_snap->modules[link.module];
  const uint8_t p = link.position;
  devices::ValueInfo info;
  const bool numeric = devices::value_info(mod.type, p, info);
  c.vkind = numeric ? info.kind : devices::ValueKind::None;
  c.role = mqtt_model::port_role(port.kind, c.vkind);
  c.linked = true;
  c.link_sn = mod.sn;
  c.link_port = port.id;
  // Judged as enabled: only whether this port fits the channel (the plugin switch is the dashboard's).
  c.issue = mqtt_model::binding_issue(mod.target[p], c.role, s_w->cfg, true, c.vkind);
  if (c.issue != BindingIssue::None)
  {
    return;
  }
  c.sn = mod.sn;
  c.position = p;
  c.port = port.id;
  c.range = mqtt_model::Range{info.min, info.max};
  devices::ObjectClass cls = devices::ObjectClass::Dout;
  uint8_t number = 0;
  c.din_number = devices::object_of_port(mod.type, p, cls, number) ? number : 0;
  c.bound = bind_topic(c, def, mod.sn, port.id);
  c.pause_seen = mod.paused[p];
  devices::ValueReport sink;
  c.sensor = c.bound && c.role == PortRole::NumberIn && devices::value_report(mod.type, p, 0.0, sink) &&
             sink.sink == devices::ValueSink::OneWire;
  c.hub = mod.hub;
  if (c.sensor && (!was_sensor || was_sn != c.sn || was_position != c.position))
  {
    restart_sensor(c);
  }
}

// Binary input port of channel `c` as bound now (mqtt_model::BinaryPort).
mqtt_model::BinaryPort binary_port(const ChanRt &c)
{
  return mqtt_model::BinaryPort{c.bound && c.role == PortRole::BinaryIn, c.sn, c.din_number};
}

// Binds channel `i` again (bind_port).  When its binary port goes away or becomes another port while it sits at 1
// (a held gesture press or level 1), the old port is owed its release (Work::releases, posted by step_inputs); the
// gesture and its queue are dropped and the new port starts from a clean delivery, so it never gets a same-value 0.
// cluio task.
void bind_channel(uint8_t i)
{
  ChanRt &c = s_w->ch[i];
  const mqtt_model::BinaryPort was = binary_port(c);
  const bool held = mqtt_model::held_press(c.gesture);
  const bool high = mqtt_model::level_high(c.delivery);
  bind_port(i);
  const mqtt_model::BinaryPort now = binary_port(c);
  if (!mqtt_model::port_left(was, now))
  {
    return;
  }
  if (mqtt_model::rebind_owes_release(was, now, held, high) &&
      !mqtt_model::release_add(s_w->releases, was.sn, was.din))
  {
    LOGW(kTag, "%s: release list full, port %lu/%u not released", s_w->cfg.ch[i].id,
         static_cast<unsigned long>(was.sn), static_cast<unsigned>(was.din));
  }
  mqtt_model::gesture_cancel(c.gesture);
  c.delivery = mqtt_model::Delivery{};
}

// True when module `sn` is in the snapshot copy (mqtt_model::ReleaseKeep).  cluio task.
bool module_listed(uint32_t sn)
{
  for (uint8_t m = 0; m < s_snap->count; ++m)
  {
    if (s_snap->modules[m].sn == sn)
    {
      return true;
    }
  }
  return false;
}

// Checks every "mqtt/..." binding of the snapshot copy (lib/plugins/mqtt_model binding_issue); keeps the first
// cfg::kCluPlugIssueMax and counts all.  Logged when the count changes.
void check_bindings()
{
  const uint8_t before = s_w->issues.count();
  s_w->issues.clear();
  for (uint8_t m = 0; m < s_snap->count; ++m)
  {
    const devices::OutputModule &mod = s_snap->modules[m];
    for (uint8_t p = 0; p < mod.port_count; ++p)
    {
      devices::PortView port;
      if (mod.target[p][0] == '\0' || !devices::port_at(mod.type, p, port))
      {
        continue;
      }
      devices::ValueInfo info;
      const bool numeric = devices::value_info(mod.type, p, info);
      const devices::ValueKind vkind = numeric ? info.kind : devices::ValueKind::None;
      const BindingIssue issue = mqtt_model::binding_issue(mod.target[p], mqtt_model::port_role(port.kind, vkind),
                                                           s_w->cfg, s_w->broker.enabled, vkind);
      if (issue == BindingIssue::None)
      {
        continue;
      }
      BindingIssueView v;
      v.sn = mod.sn;
      v.port = port.id;
      std::snprintf(v.target, sizeof v.target, "%s", mod.target[p]);
      v.issue = issue;
      s_w->issues.add(v);
    }
  }
  if (s_w->issues.count() != before)
  {
    LOGW(kTag, "port bindings with an irregularity: %u", static_cast<unsigned>(s_w->issues.count()));
  }
}

// Copies the snapshot when its seq changed or broker settings were taken (lib/plugins/mqtt_model refresh_step) and
// binds every channel again; changed input topics are subscribed again, outputs re-checked.  With the input mirror
// on, a moved input seq alone copies the values without binding again.
void refresh_bindings()
{
  if (s_snap == nullptr)
  {
    return;
  }
  const uint32_t seq = grenton::port_outputs_seq();
  const uint32_t in_seq = grenton::port_inputs_seq();
  const bool outputs_moved = seq != s_w->last_seq;
  const bool inputs_moved = mqtt_mirror::wants_inputs() && in_seq != s_w->last_in_seq;
  const mqtt_model::RefreshStep step = mqtt_model::refresh_step(outputs_moved, inputs_moved, s_w->settings_rebind);
  if (!step.copy || !grenton::copy_port_outputs(*s_snap))
  {
    return;
  }
  s_w->last_in_seq = in_seq;
  if (!step.rebind)
  {
    return;
  }
  s_w->last_seq = seq;
  s_w->settings_rebind = false;
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    bind_channel(i);
  }
  // An owed release of a module that left the list has no port any more.
  mqtt_model::release_prune(s_w->releases, module_listed);
  check_bindings();
  s_w->resubscribe = true;
}

// Drops channel `i`'s subscription: the broker call only when no other channel and no listen session uses the
// topic (lib/plugins/mqtt_model unsubscribe_needed); a shared topic is only forgotten by this channel.  A refused
// call keeps the subscription (tried again in the next loop).  cluio task, connected.
void release_subscription(uint8_t i)
{
  const char *subs[cfg::kMqttMaxChannels];
  for (std::size_t k = 0; k < cfg::kMqttMaxChannels; ++k)
  {
    subs[k] = s_w->ch[k].subscribed;
  }
  const char *listen = s_w->listen.subscribed ? s_w->listen.filter : nullptr;
  ChanRt &c = s_w->ch[i];
  if (!mqtt_model::unsubscribe_needed(c.subscribed, subs, cfg::kMqttMaxChannels, i, listen) ||
      mqtt::unsubscribe(c.subscribed))
  {
    c.subscribed[0] = '\0';
  }
}

// Brings the subscriptions of the connection in line with the input topics (lib/plugins/mqtt_model
// subscription_topic): a topic no channel (and no listen session) uses any more is unsubscribed, a new one
// subscribed.  A refused call is tried again in the next loop; at most cfg::kMqttSubscribesPerStep calls per loop,
// the remaining channels follow in the next loops in list order.
void sync_subscriptions()
{
  if (!s_w->connected || !s_w->resubscribe)
  {
    return;
  }
  bool all_done = true;
  uint8_t sent = 0;
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    ChanRt &c = s_w->ch[i];
    // Every non-paused input, bound or not, so an unbound one still shows its last value.
    const char *want = mqtt_model::subscription_topic(s_w->cfg.ch[i], c.bound, c.topic);
    if (std::strcmp(c.subscribed, want) == 0)
    {
      continue;
    }
    // An unsubscribe and a subscribe each count, so a channel may need two calls.
    const uint8_t calls = static_cast<uint8_t>((c.subscribed[0] != '\0' ? 1 : 0) + (want[0] != '\0' ? 1 : 0));
    if (!mqtt_model::subscribe_call_allowed(static_cast<uint8_t>(sent + calls - 1), cfg::kMqttSubscribesPerStep))
    {
      all_done = false;
      break;
    }
    sent = static_cast<uint8_t>(sent + calls);
    if (c.subscribed[0] != '\0')
    {
      release_subscription(i);
    }
    if (want[0] != '\0' && c.subscribed[0] == '\0')
    {
      if (mqtt::subscribe(want, mqtt_model::kQos))
      {
        copy_text(c.subscribed, sizeof c.subscribed, want);
      }
      else
      {
        all_done = false;
      }
    }
  }
  s_w->resubscribe = !all_done;
}

// --- Stage 5: inputs ---

// Posts the paused flag of value input `c` when the port does not have it yet (Z-178: a paused port is not
// "no data"); a refused post is tried again in the next loop.
void deliver_pause(ChanRt &c, bool paused)
{
  if (c.role != PortRole::NumberIn || c.pause_seen == paused)
  {
    return;
  }
  grenton::PortValueEvent ev{c.sn, c.position, false, 0.0f};
  ev.pause_report = true;
  ev.paused = paused;
  if (grenton::post_port_value(ev))
  {
    c.pause_seen = paused;
  }
}

// Posts the edge the gesture of binary input `c` wants at `now_ms` through the port input path; a refused post is
// tried again in the next loop, so the press time counts from the posted press.  A posted edge is the port's last
// level for the level messages (delivery_mark).
void deliver_gesture(ChanRt &c, uint32_t now_ms)
{
  const mqtt_model::GestureEdge edge = mqtt_model::gesture_edge(c.gesture, now_ms);
  if (edge == mqtt_model::GestureEdge::None)
  {
    return;
  }
  const bool press = edge == mqtt_model::GestureEdge::Press;
  grenton::PortInputEvent ev{c.sn, c.din_number, press, 1};
  if (grenton::post_port_input(ev))
  {
    mqtt_model::gesture_posted(c.gesture, now_ms);
    mqtt_model::delivery_mark(c.delivery, press ? 1.0 : 0.0);
  }
}

// Posts the pending value or "no data" of input channel `c` to grenton; a refused post stays pending.  A
// sensor's "no data" carries the disconnect report, its value the identity and the connect report its
// object still needs (recorded only when the post is taken).
void deliver_input(ChanRt &c)
{
  if (c.no_data_pending)
  {
    grenton::PortValueEvent ev{c.sn, c.position, false, 0.0f};
    ev.lost = c.sensor && c.lost_pending;
    c.no_data_pending = !grenton::post_port_value(ev);
    c.lost_pending = c.lost_pending && c.no_data_pending;
  }
  const bool binary = c.role == PortRole::BinaryIn;
  if (!mqtt_model::delivery_due(c.delivery, binary))
  {
    mqtt_model::delivery_skip(c.delivery);
    return;
  }
  bool posted = false;
  if (binary)
  {
    grenton::PortInputEvent ev{c.sn, c.din_number, c.delivery.value != 0.0, 1};
    posted = grenton::post_port_input(ev);
  }
  else
  {
    grenton::PortValueEvent ev{c.sn, c.position, true, static_cast<float>(c.delivery.value)};
    const onewire_model::SensorReport rep =
        c.sensor ? onewire_model::sensor_value_report(c.link) : onewire_model::SensorReport{};
    ev.has_ident = rep.ident;
    ev.hub_sn = c.hub;
    ev.sensor_sn = c.sn;
    posted = grenton::post_port_value(ev);
    if (posted && c.sensor)
    {
      onewire_model::sensor_value_sent(c.link);
    }
  }
  if (posted)
  {
    mqtt_model::delivery_done(c.delivery);
  }
}

// Timeout of input channel `c` (definition `def`) after the "no data" time of the settings (D-41): "no data"
// of the port once; for a sensor input it is the loss of the sensor (the disconnect report once,
// lib/plugins/mqtt_model sensor_tick).
void tick_input(ChanRt &c, const mqtt_model::Channel &def, uint32_t now_ms)
{
  const uint32_t timeout_s = s_w->broker.timeout_s;
  const bool had_value = c.input.has_value;
  bool disconnect = false;
  if (c.sensor)
  {
    disconnect = mqtt_model::sensor_tick(c.link, c.input, now_ms, timeout_s, def.paused).disconnect;
  }
  else
  {
    mqtt_model::input_tick(c.input, now_ms, timeout_s, def.paused);
  }
  if (!had_value || c.input.has_value)
  {
    return;
  }
  LOGW(kTag, "%s: no message for %lu s%s", def.id, static_cast<unsigned long>(timeout_s),
       disconnect ? ", sensor lost" : "");
  c.no_data_pending = c.role == PortRole::NumberIn;
  c.lost_pending = c.lost_pending || disconnect;
  mqtt_model::delivery_skip(c.delivery);
}

// Posts the gesture edge or pending value of bound input `c` at `now_ms`.  A binary port owed a release by a settings
// reload takes nothing new until that release is posted; a running gesture owns the port, so a replayed level waits
// until its release (which then replaces it).  cluio task.
void deliver_port(ChanRt &c, uint32_t now_ms)
{
  const bool binary = c.role == PortRole::BinaryIn;
  const bool owed = binary && mqtt_model::release_owed(s_w->releases, c.sn, c.din_number);
  if (mqtt_model::gesture_turn(binary, owed))
  {
    deliver_gesture(c, now_ms);
  }
  if (mqtt_model::level_turn(binary, owed, mqtt_model::gesture_active(c.gesture)))
  {
    deliver_input(c);
  }
}

// Timeouts and deliveries of every bound input channel.  When Lua was loaded again the last values are
// handed over once more, also for a paused channel (it only ignores new messages), except a sensor input
// that does not deliver (paused or lost): its new object stays disconnected.
void step_inputs(uint32_t now_ms, bool lua_reloaded)
{
  // Releases owed by a settings reload or a binding change go first; refused ones are tried again in the next loop.
  // New Lua objects start released, so a release still owed then would only reach a port at 0: dropped.
  if (lua_reloaded)
  {
    mqtt_model::release_clear(s_w->releases);
  }
  mqtt_model::release_flush(s_w->releases, post_release);
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    ChanRt &c = s_w->ch[i];
    const mqtt_model::Channel &def = s_w->cfg.ch[i];
    if (def.dir != Dir::In || !c.bound)
    {
      continue;
    }
    if (lua_reloaded)
    {
      // New objects start released: no release edge to them, the queue goes.
      mqtt_model::gesture_lua_reload(c.gesture, c.delivery);
    }
    else if (def.paused)
    {
      // No stuck press: a paused channel gets the release at once, the queue goes.
      mqtt_model::gesture_abort(c.gesture);
    }
    // The "no data" time never ends a running gesture for lack of messages.
    if (!mqtt_model::gesture_active(c.gesture))
    {
      tick_input(c, def, now_ms);
    }
    if (lua_reloaded && c.sensor)
    {
      onewire_model::sensor_reset(c.link);
    }
    if (lua_reloaded && (c.sensor ? onewire_model::sensor_replay(c.link) : c.input.has_value))
    {
      mqtt_model::delivery_replay(c.delivery);
    }
    deliver_pause(c, def.paused);
    deliver_port(c, now_ms);
  }
}

// --- Stage 6: outputs ---

// Module `sn` of the snapshot copy, or nullptr when the list has none.  cluio task.
const devices::OutputModule *snap_module(uint32_t sn)
{
  for (uint8_t m = 0; m < s_snap->count; ++m)
  {
    if (s_snap->modules[m].sn == sn)
    {
      return &s_snap->modules[m];
    }
  }
  return nullptr;
}

// Records a sent output `value` of channel `c` for the page (the plain value, not the JSON around it) and counts it.
void note_output_sent(ChanRt &c, bool binary, double value, uint32_t now_ms)
{
  mqtt_model::output_sent(c.output, s_w->payload);
  if (binary)
  {
    mqtt_model::format_binary(value != 0.0, c.value, sizeof c.value);
  }
  else
  {
    mqtt_model::format_number(value, c.value, sizeof c.value);
  }
  c.value_ms = now_ms;
  count_sent(now_ms, 1);
}

// Builds the payload of `value` in s_w->payload (plain or JSON under the field path) and returns true when it is due
// (changed, forced, not paused).  The buffer holds out_payload_max(cfg::kMqttFieldMax) (static_assert at the top), so
// the build cannot fail.
bool output_payload_due(ChanRt &c, const mqtt_model::Channel &def, bool binary, double value, bool force)
{
  return mqtt_model::format_output(binary, value, def.field, s_w->payload, sizeof s_w->payload) &&
         mqtt_model::output_due(c.output, s_w->payload, force, def.paused);
}

// Publishes every bound output whose payload changed (all of them after a connect or a Lua load), except
// the paused ones, while the loop's send budget allows (the rest in the next loop).  The payload is built here,
// plain or as JSON under the field path (format_output).  A refused publish is counted and tried again in the next
// loop.
void step_outputs(uint32_t now_ms, mqtt_model::SendBudget &budget)
{
  if (!s_w->connected || !s_w->lua_loaded || s_snap == nullptr)
  {
    return;
  }
  const bool force = s_w->force_outputs;
  bool all_sent = true;
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    ChanRt &c = s_w->ch[i];
    const mqtt_model::Channel &def = s_w->cfg.ch[i];
    if (def.dir != Dir::Out || !c.bound)
    {
      continue;
    }
    if (!mqtt_model::send_allowed(budget, millis()))
    {
      all_sent = false;
      break;
    }
    char *const payload = s_w->payload;
    const devices::OutputModule *mod = snap_module(c.sn);
    if (mod == nullptr)
    {
      continue;
    }
    const bool binary = c.role == PortRole::BinaryOut;
    const double value = binary ? (mod->value[c.position] != 0 ? 1.0 : 0.0) : mod->level[c.position];
    if (!output_payload_due(c, def, binary, value, force))
    {
      continue;
    }
    // One QoS for every channel and never retain (D-41).
    mqtt_model::send_used(budget);
    if (mqtt::publish(c.topic, payload, mqtt_model::kQos, false))
    {
      note_output_sent(c, binary, value, now_ms);
    }
    else
    {
      ++s_w->status.publish_failed;
      s_w->last_publish_failed_ms = now_ms;
      all_sent = false;
    }
  }
  s_w->force_outputs = force && !all_sent;
}

// True when a bound output channel publishes the port at `position` of module `sn` on `topic` (the mirror then
// leaves the port to it).  cluio task (called by mqtt_mirror::step).
bool output_owns(uint32_t sn, uint8_t position, const char *topic)
{
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    const ChanRt &c = s_w->ch[i];
    if (s_w->cfg.ch[i].dir == Dir::Out && c.bound && c.sn == sn && c.position == position &&
        std::strcmp(c.topic, topic) == 0)
    {
      return true;
    }
  }
  return false;
}

// The port mirror and the kc868 temperatures (mqtt_mirror.cpp) with what is left of the loop's send budget; their
// messages count like the outputs.
void step_mirror(uint32_t now_ms, mqtt_model::SendBudget &budget)
{
  const mqtt_mirror::StepResult r =
      mqtt_mirror::step(s_snap, s_w->broker.prefix, s_w->connected, s_w->lua_loaded, now_ms, output_owns, budget);
  if (r.sent != 0)
  {
    count_sent(now_ms, r.sent);
  }
  if (r.failed != 0)
  {
    s_w->status.publish_failed += r.failed;
    s_w->last_publish_failed_ms = now_ms;
  }
}

// --- Stage 8: view ---

// Fills the health input of status `st` (`publish_age_s`: seconds since the last refused publish) and returns the
// level (lib/plugins/mqtt_model health_level).
mqtt_model::Level view_level(const MqttStatus &st, uint32_t publish_age_s)
{
  mqtt_model::HealthInput h;
  h.enabled = st.enabled;
  h.settings_valid = st.settings_valid;
  h.connected = st.connected;
  h.tls_insecure = st.tls_insecure;
  h.config_ok = !config_state_failed(st.config);
  h.no_data = st.no_data;
  h.binding_issues = st.binding_issues;
  h.decode_errors = st.decode_errors;
  h.publish_failed = st.publish_failed;
  h.decode_error_age_s = st.last_decode_error_age_s;
  h.publish_failed_age_s = publish_age_s;
  h.recent_s = cfg::kMqttRecentS;
  h.flapping = st.flapping;
  return mqtt_model::health_level(h);
}

// Copies channel `i` into its view `v` (under s_view_mu) and its last message when it changed.
void view_channel(uint8_t i, uint32_t now_ms)
{
  ChanRt &c = s_w->ch[i];
  const mqtt_model::Channel &def = s_w->cfg.ch[i];
  MqttChannelView &v = s_w->views[i];
  copy_text(v.id, sizeof v.id, def.id);
  v.dir = def.dir;
  copy_text(v.topic, sizeof v.topic, mqtt_model::subscription_topic(def, c.bound, c.topic));
  v.bound = c.bound;
  v.linked = c.linked;
  v.sn = c.linked ? c.link_sn : 0;
  v.port = c.linked ? c.link_port : "";
  v.issue = c.issue;
  v.unit = mqtt_model::value_unit(c.vkind);
  v.paused = def.paused;
  v.type = def.type;
  v.timeout_s = s_w->broker.timeout_s;
  copy_text(v.source_topic, sizeof v.source_topic, c.bound ? c.topic : def.topic);
  onewire_model::Rom rom;
  v.has_rom = onewire_model::rom_in_channel(v.source_topic, def.field, rom);
  if (v.has_rom)
  {
    onewire_model::rom_to_text(rom, v.rom);
  }
  else
  {
    v.rom[0] = '\0';
  }
  v.sensor = c.sensor;
  v.gestures = c.bound && c.role == PortRole::BinaryIn;
  v.sensor_lost = c.sensor && c.link.lost;
  v.sensor_connected = c.sensor && c.link.told;
  v.has_value = v.dir == Dir::In ? c.input.has_value : c.output.sent;
  copy_text(v.value, sizeof v.value, c.value);
  v.age_s = c.value[0] != '\0' ? (now_ms - c.value_ms) / 1000u : 0;
  v.errors = c.errors;
  v.last_error = c.last_error;
  v.rejected = c.rejected;
  copy_text(v.field, sizeof v.field, def.field);
  copy_text(v.name, sizeof v.name, def.name);
  v.has_msg = c.has_msg;
  v.msg_truncated = c.msg_truncated;
  v.msg_age_s = c.has_msg ? (now_ms - c.msg_ms) / 1000u : 0;
  if (c.msg_dirty)
  {
    std::memcpy(s_w->view_msg[i], c.msg, sizeof s_w->view_msg[i]);
    c.msg_dirty = false;
  }
}

// Builds the status and the channel views and copies them for the HTTP handlers (skipped when a
// reader holds the mutex longer than cfg::kMqttViewLockWaitMs; the next loop publishes again).
void publish_view(uint32_t now_ms)
{
  MqttStatus &st = s_w->status;
  mqtt_session::fill_status(*s_w, st, now_ms);
  st.last_decode_error_age_s = (now_ms - s_w->last_decode_ms) / 1000u;
  st.decode_errors_recent = mqtt_model::event_recent(st.decode_errors, st.last_decode_error_age_s, cfg::kMqttRecentS);
  const uint32_t publish_age_s = (now_ms - s_w->last_publish_failed_ms) / 1000u;
  st.publish_failed_recent = mqtt_model::event_recent(st.publish_failed, publish_age_s, cfg::kMqttRecentS);
  const mqtt_mirror::Status mirror = mqtt_mirror::status();
  st.mirror_ports = mirror.mirror_ports;
  st.mirror_no_memory = mirror.mirror_no_memory;
  st.temps_sensors = mirror.temps_sensors;
  st.temps_period_s = mirror.temps_period_s;
  st.channels = s_w->cfg.count;
  st.binding_issues = s_w->issues.count();
  st.config = s_w->cfg_state;
  st.no_data = 0;
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    const ChanRt &c = s_w->ch[i];
    if (mqtt_model::counts_no_data(s_w->cfg.ch[i], c.bound, c.input))
    {
      ++st.no_data;
    }
  }
  st.level = view_level(st, publish_age_s);

  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  s_w->view = st;
  s_w->view_count = s_w->cfg.count;
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    view_channel(i, now_ms);
  }
  s_w->view_issues = s_w->issues;
}

// Allocates the working state when MQTT is on: the channels from the saved copy, the CA, the settings
// (taken by the next take_changes).  Published under s_view_mu.  Without memory: false, logged once per
// episode and shown on the dashboard (MqttStatus last_error NoMemory).  The first allocation is a boot memory step
// (mem_steps).  cluio task.
bool open_work()
{
  const std::uint32_t mark = mem_steps::begin();
  void *mem = psram::allocate(sizeof(Work), "mqtt plugin state", kTag);
  void *snap = psram::allocate(sizeof(grenton::PortOutputsSnapshot), "mqtt outputs snapshot", kTag);
  // The saved-configuration copy lives only while MQTT is on (Z-187 b).
  const bool copy = mqtt::open_saved_copy();
  if (mem == nullptr || snap == nullptr || !copy)
  {
    psram::release(mem);
    psram::release(snap);
    if (copy)
    {
      mqtt::close_saved_copy();
    }
    if (!mqtt_session::set_no_memory(true))
    {
      LOGE(kTag, "plugin state alloc failed (%u + %u B): MQTT off", static_cast<unsigned>(sizeof(Work)),
           static_cast<unsigned>(sizeof(grenton::PortOutputsSnapshot)));
    }
    return false;
  }
  Work *w = new (mem) Work{};
  grenton::PortOutputsSnapshot *sn = new (snap) grenton::PortOutputsSnapshot{};
  // The saved copy is the configuration in effect; a pending one is applied by the next take_changes.
  plugins::mqtt_config_saved(w->cfg);
  w->cfg_state = mqtt_config_state();
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  if (!lock.locked())
  {
    w->~Work();
    psram::release(w);
    sn->~Outputs();
    psram::release(sn);
    mqtt::close_saved_copy();
    return false;
  }
  s_w = w;
  s_snap = sn;
  mqtt_session::set_no_memory(false);
  s_ready.store(true, std::memory_order_release);
  mqtt_session::load_ca(*w);
  mqtt_session::mark_settings_dirty();
  mem_steps::end("mqtt state", kTag, mark);
  LOGI(kTag, "plugin state allocated (%u + %u B)", static_cast<unsigned>(sizeof(Work)),
       static_cast<unsigned>(sizeof(grenton::PortOutputsSnapshot)));
  return true;
}

// True when the plugin may give its memory back: MQTT off, the client stopped, and no bound input still
// holds a value (it times out into "no data" and is replayed after a Lua load, as while the plugin ran)
// or waits for the grenton queue, and no release is still owed (Work::releases).  While such inputs keep the state
// after the switch-off this is logged once per off period (the "state freed" line follows when the last one timed
// out).  cluio task.
bool may_close()
{
  if (s_w->broker.enabled || mqtt::running())
  {
    s_w->off_hold_logged = s_w->off_hold_logged && !s_w->broker.enabled;
    return false;
  }
  uint8_t held = 0;
  for (uint8_t i = 0; i < s_w->cfg.count; ++i)
  {
    const ChanRt &c = s_w->ch[i];
    if (s_w->cfg.ch[i].dir == Dir::In && c.bound &&
        (c.input.has_value || c.no_data_pending || c.lost_pending || c.delivery.pending))
    {
      ++held;
    }
  }
  // Owed releases are posted first (step_inputs keeps trying while the plugin is off), so no port stays pressed.
  held = static_cast<uint8_t>(held + s_w->releases.count);
  if (held != 0 && !s_w->off_hold_logged)
  {
    s_w->off_hold_logged = true;
    LOGI(kTag, "plugin off, state kept until %u bound input(s) time out (%lu s)", static_cast<unsigned>(held),
         static_cast<unsigned long>(s_w->broker.timeout_s));
  }
  return held == 0;
}

// Frees the working state once MQTT is off and the client stopped.  The handlers see nullptr under
// s_view_mu; with the lock busy the next loop tries again.  cluio task.
void close_work()
{
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  s_ready.store(false, std::memory_order_release);
  Work *w = s_w;
  grenton::PortOutputsSnapshot *sn = s_snap;
  s_w = nullptr;
  s_snap = nullptr;
  mqtt_mirror::release();
  // The listen session ends with the plugin (its subscription ended with the client).
  psram::release(w->listen.mem);
  w->~Work();
  psram::release(w);
  // The snapshot's modules and port blocks belong to it: destroyed before the shell is freed (Z-187).
  if (sn != nullptr)
  {
    sn->~Outputs();
  }
  psram::release(sn);
  mqtt::close_saved_copy();
  // The next session checks the memory again before it allocates anything.
  mqtt_session::session_closed();
  LOGI(kTag, "plugin off, state freed");
}

// Largest single block a session allocates: the working state, the client task stack or the event queue storage.
constexpr uint32_t kSessionBlockBytes = [] {
  const std::size_t queue = cfg::kMqttEventQueueLen * sizeof(mqtt::Event);
  std::size_t most = sizeof(Work) > queue ? sizeof(Work) : queue;
  most = cfg::kTaskMqttClient.stack_bytes > most ? cfg::kTaskMqttClient.stack_bytes : most;
  return static_cast<uint32_t>(most);
}();

} // namespace

namespace mqtt
{

// Files and settings listener; the working state follows the switch (step).
void init()
{
  s_view_mu = xSemaphoreCreateMutexStatic(&s_view_mu_buf);
  load_config();
  mqtt_session::init(0);
}

namespace
{

// The eight stages of the header comment.
void step_session(uint32_t now_ms)
{
  // Off: no working state; it is allocated when the settings switch MQTT on and the memory check lets it start.
  if (s_w == nullptr &&
      (!mqtt_session::switched_on() || !mqtt_session::session_room(now_ms, kSessionBlockBytes) || !open_work()))
  {
    return;
  }
  supervisor::mark(supervisor::Task::CluIo, supervisor::Stage::CluIoMqtt);
  take_changes(now_ms);
  drive_client(now_ms);
  drain_events(now_ms);
  refresh_bindings();
  sync_subscriptions();

  // Lua state: a load hands the input values over again and publishes every output again.
  // A reload too fast to show Lua unloaded is seen by the load counter (status_hold::lua_reloaded).
  const LuaNow lua = lua_loaded_now();
  const bool reloaded = status_hold::lua_reloaded(lua.loaded, lua.loads, s_w->lua_loaded, s_w->lua_loads);
  s_w->lua_loaded = lua.loaded;
  s_w->lua_loads = lua.loads;
  if (reloaded)
  {
    s_w->force_outputs = true;
    mqtt_mirror::on_lua_loaded();
  }
  step_inputs(now_ms, reloaded);
  // One budget for every message of this loop: the outputs first (a Grenton change), then the mirror.
  mqtt_model::SendBudget budget = mqtt_model::send_budget(millis(), cfg::kMqttSendPerLoop, cfg::kMqttSendLoopMs);
  step_outputs(now_ms, budget);
  step_mirror(now_ms, budget);
  step_listen(now_ms);
  publish_view(now_ms);
  // Switched off and the client stopped (drive_client): give the memory back once nothing is left to do.
  if (may_close())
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

// Copy of the published status; disabled defaults before the start, while off or while the view is busy;
// the "low memory" (start refused) or "no memory" status while on without a working state.
MqttStatus mqtt_status()
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return mqtt_session::idle_status();
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  return lock.locked() && s_w != nullptr ? s_w->view : MqttStatus{};
}

// Channels in the published view (0 when busy).
size_t mqtt_channel_count()
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return 0;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  return lock.locked() && s_w != nullptr ? s_w->view_count : 0;
}

// Copy of one channel view.
bool mqtt_channel_at(size_t index, MqttChannelView &out)
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  if (!lock.locked() || s_w == nullptr || index >= s_w->view_count)
  {
    return false;
  }
  out = s_w->views[index];
  return true;
}

// Copy of the published last message of one channel.
bool mqtt_channel_message(size_t index, char *out, size_t cap)
{
  if (!s_ready.load(std::memory_order_acquire) || out == nullptr || cap == 0)
  {
    return false;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  if (!lock.locked() || s_w == nullptr || index >= s_w->view_count || !s_w->views[index].has_msg)
  {
    return false;
  }
  copy_text(out, cap, s_w->view_msg[index]);
  return true;
}

// The request waits in the work state for the next cluio loop; a newer one replaces it.
MqttListenResult mqtt_listen_request(const MqttListenRequest &req)
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return MqttListenResult::Off;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  if (!lock.locked())
  {
    return MqttListenResult::Busy;
  }
  if (s_w == nullptr)
  {
    return MqttListenResult::Off;
  }
  s_w->listen_req = req;
  s_w->listen_req_pending = true;
  return MqttListenResult::Ok;
}

// Head and topics under the view mutex; ages from the current time.
bool mqtt_listen_copy(MqttListenHead &head, MqttListenTopicView *topics, size_t cap)
{
  head = MqttListenHead{};
  if (!s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  if (!lock.locked() || s_w == nullptr)
  {
    return false;
  }
  const uint32_t now_ms = millis();
  const Listen &l = s_w->listen;
  head.active = l.active;
  head.subscribed = l.active && l.subscribed;
  head.shared = head.subscribed && !l.own_sub;
  head.no_memory = l.no_memory;
  head.cap = static_cast<uint8_t>(cfg::kMqttListenTopics);
  if (!l.active)
  {
    return true;
  }
  copy_text(head.filter, sizeof head.filter, l.filter);
  head.remaining_s = mqtt_model::listen_remaining_s(l.start_ms, l.duration_ms, now_ms);
  head.dropped = l.store.dropped;
  const uint8_t n = l.store.count < cap ? l.store.count : static_cast<uint8_t>(cap);
  for (uint8_t i = 0; i < n; ++i)
  {
    const mqtt_model::ListenEntry &e = l.store.entries[i];
    MqttListenTopicView &t = topics[i];
    copy_text(t.topic, sizeof t.topic, e.topic);
    copy_text(t.payload, sizeof t.payload, e.payload);
    t.truncated = e.truncated;
    t.age_s = (now_ms - e.at_ms) / 1000u;
    t.count = e.count;
  }
  head.count = n;
  return true;
}

// Count of the last published binding check.
size_t mqtt_binding_issue_count()
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return 0;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  return lock.locked() && s_w != nullptr ? s_w->view_issues.count() : 0;
}

// Copy of one kept binding issue.
bool mqtt_binding_issue_at(size_t index, BindingIssueView &out)
{
  if (!s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kMqttViewLockWaitMs));
  if (!lock.locked() || s_w == nullptr || index >= s_w->view_issues.kept())
  {
    return false;
  }
  out = s_w->view_issues.at(index);
  return true;
}

} // namespace plugins
