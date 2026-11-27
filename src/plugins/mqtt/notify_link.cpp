// The notifier link of the tfbus image (notify_link.h, operator 2026-11-25, Q3): the mqttio task runs one broker
// session step per cfg::kCluIoPeriodMs and then the notifier pass (notify_port), nothing else.
//
// Stages of step(): settings (broker of the MQTT settings group), client life cycle (mqtt_session drive_client),
// connection events (connect: "online" retained on <prefix>/status, last will "offline"; data events are dropped: the
// notifier's answers reach it through the client's answer slot), the published status.  The working state lives in
// PSRAM only while MQTT is on and is freed after the client stopped.
//
// Symbols: everything in plugins::notify_link (or plugins::mqtt_status), which check_symbols.py allows in the tfbus
// image (no CLU emulation symbol).
//
// Thread safety: s_w belongs to the mqttio task; s_w->view is written by it and read by HTTP handlers and the app loop
// (mqtt_status) under s_mu; s_ready is an atomic in SRAM.

#include "plugins/mqtt/notify_link.h"

#include <Arduino.h>

#include <atomic>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/mem_steps.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/sockets.h"
#include "core/supervisor.h"
#include "core/task_start.h"
#include "mqtt_text.h"
#include "notify/notify_port.h"
#include "plugins/mqtt/mqtt_client.h"
#include "plugins/mqtt/mqtt_owner.h"
#include "plugins/mqtt/mqtt_session.h"

static_assert(cfg::kTaskMqttIoBuilt, "notify_link is built only without the CLU emulation (features.py notify_link)");
static_assert(!board::kFeatures.mqtt_tls, "MQTT TLS in the tfbus image needs a CA file reader");

namespace plugins::notify_link
{
namespace
{

constexpr const char *kTag = "mqttio";

// Working state while MQTT is on (PSRAM): the broker session and its published copy (under s_mu).
struct LinkWork : mqtt_session::Session
{
  MqttStatus view;
};

// Largest single block a session allocates: the working state, the client task stack or the event queue storage.
constexpr uint32_t kSessionBlockBytes = [] {
  std::size_t most = sizeof(LinkWork);
  const std::size_t queue = cfg::kMqttEventQueueLen * sizeof(mqtt::Event);
  most = queue > most ? queue : most;
  most = cfg::kTaskMqttClient.stack_bytes > most ? cfg::kTaskMqttClient.stack_bytes : most;
  return static_cast<uint32_t>(most);
}();

LinkWork *s_w = nullptr;
StaticSemaphore_t s_mu_buf;
SemaphoreHandle_t s_mu = nullptr;
std::atomic<bool> s_ready{false};

// Allocates the working state (PSRAM); without memory false, logged once per episode and shown as last_error
// NoMemory.  mqttio task, client stopped.
bool open_work()
{
  const std::uint32_t mark = mem_steps::begin();
  void *mem = psram::allocate(sizeof(LinkWork), "mqtt link state", kTag);
  if (mem == nullptr)
  {
    if (!mqtt_session::set_no_memory(true))
    {
      LOGE(kTag, "link state alloc failed (%u B): MQTT off", static_cast<unsigned>(sizeof(LinkWork)));
    }
    return false;
  }
  LinkWork *w = new (mem) LinkWork{};
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kMqttLinkLockWaitMs));
  if (!lock.locked())
  {
    w->~LinkWork();
    psram::release(w);
    return false;
  }
  s_w = w;
  mqtt_session::set_no_memory(false);
  s_ready.store(true, std::memory_order_release);
  mqtt_session::load_ca(*w);
  mqtt_session::mark_settings_dirty();
  mem_steps::end("mqtt link state", kTag, mark);
  LOGI(kTag, "link state allocated (%u B)", static_cast<unsigned>(sizeof(LinkWork)));
  return true;
}

// Frees the working state once MQTT is off and the client stopped; with the lock busy the next loop tries again.
// mqttio task.
void close_work()
{
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kMqttLinkLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  s_ready.store(false, std::memory_order_release);
  LinkWork *w = s_w;
  s_w = nullptr;
  w->~LinkWork();
  psram::release(w);
  mqtt_session::session_closed();
  LOGI(kTag, "link off, state freed");
}

// Connection events; data events are dropped (no channels: nothing subscribes except the notifier's answer topic,
// whose messages the client keeps in the answer slot).
void drain_events(uint32_t now_ms)
{
  mqtt::Event &ev = s_w->event;
  for (size_t n = 0; n < cfg::kMqttEventsPerLoop && mqtt::take(ev); ++n)
  {
    switch (ev.kind)
    {
    case mqtt::EventKind::Connected:
      mqtt_session::on_connected(*s_w, now_ms);
      break;
    case mqtt::EventKind::Disconnected:
      mqtt_session::on_disconnected(*s_w);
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

// Builds the status (session fields and the health level of lib/plugins/mqtt_model) and copies it for the readers;
// skipped when a reader holds the lock (the next loop publishes again).
void publish_view(uint32_t now_ms)
{
  LinkWork &w = *s_w;
  MqttStatus &st = w.status;
  mqtt_session::fill_status(w, st, now_ms);
  mqtt_model::HealthInput h;
  h.enabled = st.enabled;
  h.settings_valid = st.settings_valid;
  h.connected = st.connected;
  h.flapping = st.flapping;
  h.recent_s = cfg::kMqttRecentS;
  st.level = mqtt_model::health_level(h);
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kMqttLinkLockWaitMs));
  if (lock.locked())
  {
    w.view = st;
  }
}

// One session step (the stages of the header comment).
void step_session(uint32_t now_ms)
{
  if (s_w == nullptr &&
      (!mqtt_session::switched_on() || !mqtt_session::session_room(now_ms, kSessionBlockBytes) || !open_work()))
  {
    return;
  }
  supervisor::mark(mqtt_owner::kTask, mqtt_owner::kStep);
  if (mqtt_session::take_settings_dirty() && mqtt_session::load_broker(*s_w, nullptr))
  {
    s_w->restart = true;
  }
  mqtt_session::drive_client(*s_w, now_ms, nullptr);
  drain_events(now_ms);
  publish_view(now_ms);
  if (!s_w->broker.enabled && !mqtt::running())
  {
    close_work();
  }
}

// mqttio task body: registers with the supervisor, prepares its lwIP semaphore (Z-742), registers the settings
// listener, then one session step and one notifier pass per cfg::kCluIoPeriodMs (the pass also while MQTT is off).
void task_mqttio(void *)
{
  supervisor::register_task(mqtt_owner::kTask);
  sockets::prepare_task();
  LOGI(kTag, "mqttio task started");
  mqtt_session::init(0);
  while (true)
  {
    supervisor::feed(mqtt_owner::kTask);
    const uint32_t now_ms = static_cast<uint32_t>(millis());
    step_session(now_ms);
    notify_port::pass(s_w != nullptr && s_w->broker.enabled);
    supervisor::mark(mqtt_owner::kTask, supervisor::Stage::Idle);
    vTaskDelay(pdMS_TO_TICKS(cfg::kCluIoPeriodMs));
  }
}

} // namespace


// The status lock first, then the task (stack placement cfg::kTaskMqttIo.psram_stack; task_start logs a failure with
// the memory figures).
void start()
{
  s_mu = xSemaphoreCreateMutexStatic(&s_mu_buf);
  if (!task_start::start(cfg::kTaskMqttIo, task_mqttio, nullptr, nullptr))
  {
    LOGE(kTag, "mqttio task create failed");
  }
}

// The session fields only (the API names of the full image's "mqtt" section).
void fill_status(JsonObject out)
{
  const MqttStatus st = mqtt_status();
  out["enabled"] = st.enabled;
  out["level"] = mqtt_model::level_name(st.level);
  out["settings_valid"] = st.settings_valid;
  out["running"] = st.running;
  out["connected"] = st.connected;
  out["last_error"] = mqtt_model::last_error_name(st.last_error);
  if (st.last_error != mqtt_model::LastError::None)
  {
    out["last_error_age_s"] = st.last_error_age_s;
  }
  out["rx_total"] = st.rx_total;
  out["tx_total"] = st.tx_total;
  out["connects"] = st.connects;
  out["flapping"] = st.flapping;
  out["events_dropped"] = st.events_dropped;
  out["prefix"] = static_cast<const char *>(st.prefix);
}

} // namespace plugins::notify_link

// --- Public API (plugins.h) ---

namespace plugins
{

// The published status; the idle status (off, low memory, no memory) without a working state or with the lock busy.
MqttStatus mqtt_status()
{
  using namespace notify_link;
  if (!s_ready.load(std::memory_order_acquire) || s_mu == nullptr)
  {
    return mqtt_session::idle_status();
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kMqttLinkLockWaitMs));
  return lock.locked() && s_w != nullptr ? s_w->view : MqttStatus{};
}

} // namespace plugins
