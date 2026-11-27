// Broker session of the MQTT plugin (mqtt_session.h): broker settings, client life cycle, availability topic,
// counters and errors, the start memory check and the settings listener, shared by the channel plugin
// (mqtt_plugin.cpp), the alarm gateway (mqtt_gate.cpp) and the notifier link of the tfbus image (notify_link.cpp).
//
// Thread safety: the Session belongs to the owner task (mqtt_owner.h: cluio, or mqttio in the tfbus image; "cluio"
// below stands for it).  s_settings_dirty is set by the settings listener (task of the
// change); s_no_memory and s_low_memory are set by the cluio task and read by idle_status() from any task (atomics);
// s_gate belongs to the cluio task.

#include "plugins/mqtt/mqtt_session.h"

#include <esp_heap_caps.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>

#include "core/config_store.h"
#include "core/heap_timing.h"
#include "core/log.h"
#include "core/mem_busy.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "mqtt_text.h"
#include "net/net.h"
#include "net_text.h"
#include "plugins/mqtt/mqtt_owner.h"
#include "plugins/mqtt/mqtt_plugin.h"

namespace plugins::mqtt_session
{
namespace
{

constexpr const char *kTag = "mqtt";

// Heap of the start check: internal RAM, the RAM the client's task stack, buffers and socket take on every board.
constexpr uint32_t kInternalCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

std::atomic<bool> s_settings_dirty{true};
// Groups the settings listener reacts to (MQTT, network, and the user's own).
uint32_t s_listen_bits = 0;
// MQTT is on but the working state could not be allocated (dashboard: error "brak pamięci"); the log line is written
// once per episode by the user.  Set by the cluio task.
std::atomic<bool> s_no_memory{false};
// MQTT is on but the start check found too little internal RAM for the session (dashboard: last_error low_memory,
// Z-742); the gate repeats the check every cfg::kMqttReconnectMs.  Gate: cluio task only; flag: set by cluio.
std::atomic<bool> s_low_memory{false};
mqtt_model::SessionGate s_gate{cfg::kMqttReconnectMs};

// Settings listener (task of the change): only raises the flag (CLAUDE.md §2).  The host name changes the default
// prefix and client id, so the network group counts too.
void on_settings(uint32_t changed)
{
  if ((changed & s_listen_bits) != 0)
  {
    s_settings_dirty.store(true, std::memory_order_release);
  }
}

// Connection parameters of broker settings `b` (lib/plugins/mqtt_model connection_changed).
mqtt_model::ConnectionParams connection_of(const Broker &b)
{
  mqtt_model::ConnectionParams p;
  p.uri = b.uri;
  p.user = b.user;
  p.pass = b.pass;
  p.client_id = b.client_id;
  p.status_topic = b.status_topic;
  p.keepalive_s = b.keepalive_s;
  p.verify = static_cast<uint8_t>(b.verify);
  p.tls = b.tls;
  return p;
}

// Parses the broker URL `uri`: true when valid, `tls` = "mqtts://".  Kept out of load_broker() so its parse buffer
// is not on the same stack frame as the settings copy (cluio stack, frame limit 1 KB).
[[gnu::noinline]] bool broker_url_ok(const char *uri, bool &tls)
{
  net_broker::BrokerUrl url;
  const bool ok = net_broker::parse_broker_url(uri, url);
  tls = ok && url.tls;
  return ok;
}

// Starts the client with the broker settings; a failure waits cfg::kMqttReconnectMs before the next try.
void start_client(Session &ss, uint32_t now_ms)
{
  const Broker &b = ss.broker;
  mqtt::StartConfig sc;
  sc.uri = b.uri;
  sc.user = b.user;
  sc.pass = b.pass;
  sc.client_id = b.client_id;
  sc.lwt_topic = b.status_topic;
  sc.keepalive_s = b.keepalive_s;
  sc.tls = b.tls;
  sc.verify = b.verify;
  sc.ca_pem = ss.ca_len > 0 ? ss.ca : nullptr;
  sc.ca_len = ss.ca_len;
  const mqtt::StartResult r = mqtt::start(sc);
  if (r == mqtt::StartResult::Ok)
  {
    ss.start_retry.reset();
    ss.announced.started(b.status_topic); // fits: both buffers are cfg::kMqttTopicMax + 1
  }
  else
  {
    note_error(ss, r == mqtt::StartResult::NoMemory ? mqtt_model::LastError::NoMemory : mqtt_model::LastError::Config,
               now_ms);
    ss.start_retry.mark(now_ms);
  }
}

// Status while MQTT is on without a working state: on, last error `error` (NoMemory: the state could not be
// allocated; LowMemory: the start check refused the session), level from the same health rule as a running plugin.
MqttStatus off_error_status(mqtt_model::LastError error)
{
  MqttStatus st;
  st.enabled = true;
  st.last_error = error;
  mqtt_model::HealthInput h;
  h.enabled = true;
  st.level = mqtt_model::health_level(h);
  return st;
}

} // namespace

// Listener for the MQTT and network groups plus the user's bits; the first step reads the settings.
void init(uint32_t extra_bits)
{
  s_listen_bits = config_store::kChangedMqtt | config_store::kChangedNetwork | extra_bits;
  if (!config_store::add_listener(on_settings))
  {
    LOGE(kTag, "settings listener not registered: changes apply after a restart");
    config_store::note_listener_missing(kTag);
  }
  s_settings_dirty.store(true, std::memory_order_release);
}

// Clears and returns the flag.
bool take_settings_dirty()
{
  return s_settings_dirty.exchange(false, std::memory_order_acq_rel);
}

// Sets the flag.
void mark_settings_dirty()
{
  s_settings_dirty.store(true, std::memory_order_release);
}

// A disabled plugin only looks when the settings changed.
bool switched_on()
{
  if (!s_settings_dirty.load(std::memory_order_acquire))
  {
    return false;
  }
  if (config_store::flag(&settings::Settings::mqtt_enabled))
  {
    return true;
  }
  s_settings_dirty.store(false, std::memory_order_release);
  s_no_memory.store(false, std::memory_order_release);
  // Switched off: a refused start is forgotten, the next switch-on checks the memory at once.
  s_low_memory.store(false, std::memory_order_release);
  mqtt_model::session_reset(s_gate);
  return false;
}

// Checked at once after a reset of the gate, then every cfg::kMqttReconnectMs while refused (the last result in
// between).  A due check waits (false, nothing stored) while a web request runs (core/mem_busy), so the blocks of a
// reply in flight are not read as missing room; the next loop pass asks again.  A refusal is logged once per episode
// with the figures and shown on the dashboard (s_low_memory).
bool session_room(uint32_t now_ms, uint32_t block_bytes)
{
  const mqtt_model::GateStep gate = mqtt_model::session_gate_step(s_gate, now_ms, mem_busy::active());
  if (gate == mqtt_model::GateStep::Wait)
  {
    return false;
  }
  if (gate == mqtt_model::GateStep::UseLast)
  {
    return s_gate.last == mqtt_model::SessionMemory::Fits;
  }
  static heap_timing::Site s_site{"mqtt start largest"};
  const auto free_b = static_cast<uint32_t>(heap_caps_get_free_size(kInternalCaps));
  const auto largest = static_cast<uint32_t>(heap_timing::largest_free_block(kInternalCaps, s_site));
  const mqtt_model::SessionMemory r =
      mqtt_model::session_memory(free_b, largest, cfg::kMqttStartFreeBytes, block_bytes);
  if (mqtt_model::session_record(s_gate, now_ms, r))
  {
    LOGW(kTag, "session not started: internal free %u B (start needs %u B), largest block %u B (needs %u B)",
         static_cast<unsigned>(free_b), static_cast<unsigned>(cfg::kMqttStartFreeBytes),
         static_cast<unsigned>(largest), static_cast<unsigned>(block_bytes));
  }
  s_low_memory.store(r != mqtt_model::SessionMemory::Fits, std::memory_order_release);
  return r == mqtt_model::SessionMemory::Fits;
}

// Stores the flag and returns the previous value.
bool set_no_memory(bool on)
{
  return s_no_memory.exchange(on, std::memory_order_acq_rel);
}

// Resets the start gate.
void session_closed()
{
  mqtt_model::session_reset(s_gate);
}

// Low memory wins over no memory; otherwise the disabled defaults.
MqttStatus idle_status()
{
  if (s_low_memory.load(std::memory_order_acquire))
  {
    return off_error_status(mqtt_model::LastError::LowMemory);
  }
  if (!s_no_memory.load(std::memory_order_acquire))
  {
    return MqttStatus{};
  }
  MqttStatus st = off_error_status(mqtt_model::LastError::NoMemory);
  st.no_memory = true;
  return st;
}

// Copies the broker settings, decides validity (URL, prefix, CA in CA mode) and the topics in effect.  The "no data"
// time and the on/off switch apply without a restart (client_action handles the switch).  The settings copy is a heap
// block (a whole Settings exceeds the frame limit of the cluio stack); without memory nothing changes and the error is
// logged (it runs only on a settings change).
bool load_broker(Session &ss, SettingsHook hook)
{
  const psram::Array<settings::Settings> copy = config_store::copy();
  if (!copy)
  {
    LOGE(kTag, "settings: no memory for the settings copy");
    return false;
  }
  const settings::Settings &s = copy[0];
  Broker &b = ss.staged;
  // Reset in place: `b = Broker{}` would put a second Broker on the 6 KB cluio stack (Z-189).
  b.~Broker();
  ::new (&b) Broker();
  b.enabled = s.mqtt_enabled;
  b.keepalive_s = s.mqtt_keepalive_s;
  b.timeout_s = s.mqtt_timeout_s;
  std::snprintf(b.uri, sizeof b.uri, "%s", s.mqtt_url);
  std::snprintf(b.user, sizeof b.user, "%s", s.mqtt_user);
  std::snprintf(b.pass, sizeof b.pass, "%s", s.mqtt_pass);
  std::snprintf(b.client_id, sizeof b.client_id, "%s", s.mqtt_client_id[0] != '\0' ? s.mqtt_client_id : s.hostname);
  b.verify = std::strcmp(s.mqtt_tls_verify, "ca") == 0     ? mqtt::TlsVerify::Ca
             : std::strcmp(s.mqtt_tls_verify, "none") == 0 ? mqtt::TlsVerify::None
                                                           : mqtt::TlsVerify::Bundle;
  const bool url_ok = broker_url_ok(b.uri, b.tls);
  const bool prefix_ok = mqtt_model::effective_prefix(b.prefix, sizeof b.prefix, s.mqtt_prefix, s.hostname) &&
                         mqtt_model::status_topic(b.status_topic, sizeof b.status_topic, b.prefix);
  const bool ca_missing = b.tls && b.verify == mqtt::TlsVerify::Ca && ss.ca_len == 0;
  // Settings restored from NVS or a backup bypass the PUT check: a board without MQTT TLS refuses mqtts:// here too.
  const bool tls_ok = !b.tls || board::kFeatures.mqtt_tls;
  b.valid = url_ok && prefix_ok && !ca_missing && tls_ok;
  const mqtt_model::LastError err = mqtt_model::settings_error(b.enabled, b.tls, board::kFeatures.mqtt_tls, ca_missing);
  if (err != mqtt_model::LastError::None)
  {
    ss.status.last_error = err;
  }
  if (hook != nullptr)
  {
    hook(s);
  }
  const bool changed = mqtt_model::connection_changed(connection_of(ss.broker), connection_of(b));
  LOGI(kTag, "settings: %s, %s%s", b.enabled ? "on" : "off", b.valid ? "valid" : "invalid",
       b.tls ? (b.verify == mqtt::TlsVerify::None ? ", TLS not verified" : ", TLS") : "");
  ss.broker = b;
  return changed;
}

// Without MQTT over TLS on the board there is no CA (nothing read).
void load_ca(Session &ss)
{
  if constexpr (board::kFeatures.mqtt_tls)
  {
    ss.ca_len = mqtt::read_ca(ss.ca, sizeof ss.ca);
  }
  else
  {
    ss.ca_len = 0;
  }
}

// None is ignored; a new cause is logged.
void note_error(Session &ss, mqtt_model::LastError e, uint32_t now_ms)
{
  if (e == mqtt_model::LastError::None)
  {
    return;
  }
  if (e != ss.status.last_error)
  {
    LOGW(kTag, "client error: %s", mqtt_model::last_error_name(e));
  }
  ss.status.last_error = e;
  ss.last_error_ms = now_ms;
}

// Per second, per minute and total.
void count_sent(Session &ss, uint32_t now_ms, uint32_t n)
{
  mqtt_model::rate_add(ss.tx, now_ms, n);
  mqtt_model::rate_add(ss.tx_min, now_ms, n);
  ss.status.tx_total += n;
}

// Per second, per minute and total.
void count_received(Session &ss, uint32_t now_ms, uint32_t n)
{
  mqtt_model::rate_add(ss.rx, now_ms, n);
  mqtt_model::rate_add(ss.rx_min, now_ms, n);
  ss.status.rx_total += n;
}

// The stop may wait for the client lock (Z-574): the client watchdog stage, fed after it and back to the MQTT stage.
void stop_marked(Session &ss, StopHook after)
{
  supervisor::mark(mqtt_owner::kTask, mqtt_owner::kClient);
  mqtt::stop(ss.announced.topic());
  ss.announced.stopped();
  ss.connected = false;
  if (after != nullptr)
  {
    after();
  }
  supervisor::feed(mqtt_owner::kTask);
  supervisor::mark(mqtt_owner::kTask, mqtt_owner::kStep);
}

// The decision is lib/plugins/mqtt_model client_action; start and stop run under the client stage of the supervisor.
void drive_client(Session &ss, uint32_t now_ms, StopHook after)
{
  mqtt_model::ClientInputs in;
  in.enabled = ss.broker.enabled;
  in.settings_valid = ss.broker.valid;
  in.network_up = net::status().uplink_up && ss.start_retry.due(now_ms);
  in.running = mqtt::running();
  in.restart = ss.restart;
  const mqtt_model::ClientAction action = mqtt_model::client_action(in);
  if (!in.running)
  {
    ss.restart = false; // nothing to restart: the next start takes the new settings
  }
  if (action == mqtt_model::ClientAction::None)
  {
    return;
  }
  if (action == mqtt_model::ClientAction::Stop)
  {
    stop_marked(ss, after);
    ss.restart = false;
    return;
  }
  supervisor::mark(mqtt_owner::kTask, mqtt_owner::kClient);
  start_client(ss, now_ms);
  supervisor::feed(mqtt_owner::kTask);
  supervisor::mark(mqtt_owner::kTask, mqtt_owner::kStep);
}

// Connected, counted, error cleared, "online" retained (QoS 1) on the status topic.
void on_connected(Session &ss, uint32_t now_ms)
{
  ss.connected = true;
  ++ss.status.connects;
  mqtt_model::flap_connected(ss.flap, now_ms);
  ss.status.last_error = mqtt_model::LastError::None;
  LOGI(kTag, "connected to %s", ss.broker.uri);
  if (!mqtt::publish(ss.announced.topic(), mqtt_model::kOnline, 1, true))
  {
    LOGW(kTag, "online status not sent");
  }
  count_sent(ss, now_ms, 1);
}

// Logged only on the change from connected.
void on_disconnected(Session &ss)
{
  if (ss.connected)
  {
    LOGW(kTag, "disconnected");
  }
  ss.connected = false;
}

// lib/plugins/mqtt_model classify_error on the copied error fields.
void on_error(Session &ss, const mqtt::Event &ev, uint32_t now_ms)
{
  note_error(ss, mqtt_model::classify_error(ev.err_type, ev.connect_code, ev.tls_error, ev.transport), now_ms);
}

// Only the session fields; the user adds its own and the level.
void fill_status(Session &ss, MqttStatus &st, uint32_t now_ms)
{
  const Broker &b = ss.broker;
  st.enabled = b.enabled;
  st.settings_valid = b.valid;
  st.running = mqtt::running();
  st.connected = ss.connected;
  st.tls = b.tls;
  st.tls_insecure = b.tls && b.verify == mqtt::TlsVerify::None;
  st.ca_present = ss.ca_len > 0;
  st.rx_per_s = mqtt_model::rate_value(ss.rx, now_ms);
  st.tx_per_s = mqtt_model::rate_value(ss.tx, now_ms);
  st.rx_per_min = mqtt_model::rate_value(ss.rx_min, now_ms);
  st.tx_per_min = mqtt_model::rate_value(ss.tx_min, now_ms);
  st.flapping = mqtt_model::flap_active(ss.flap, now_ms, cfg::kMqttFlapWindowMs, cfg::kMqttFlapConnects);
  st.events_dropped = mqtt::dropped_events();
  st.last_error_age_s = (now_ms - ss.last_error_ms) / 1000u;
  std::snprintf(st.prefix, sizeof st.prefix, "%s", b.prefix);
}

} // namespace plugins::mqtt_session
