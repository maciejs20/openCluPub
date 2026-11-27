#pragma once

// Broker session of the MQTT plugin (docs/clu-plugins.md 12, docs/gate-alarm/alarm.md 6.4): the broker settings in
// effect, the client life cycle (start, stop, reconnect), the availability topic "<prefix>/status" with its last will,
// the connection counters and errors, the memory check before a session and the settings listener.  Internal to the
// plugins module.  Three users build on it: the channel plugin (mqtt_plugin.cpp, full and LITE images), the alarm
// gateway (mqtt_gate.cpp, gatealarm image) and the notifier link (notify_link.cpp, tfbus image, operator 2026-11-25);
// each embeds a Session in its own working state.
//
// Threads: every function from the owner task only (mqtt_owner.h: cluio, or mqttio in the tfbus image; "cluio" below
// stands for it), except idle_status() (any task) and the settings listener (task
// of the change, sets a flag only).

#include <cstddef>
#include <cstdint>

#include "app/app_config.h"
#include "bsp/board.h"
#include "mqtt_topics_state.h"
#include "plugins/mqtt/mqtt_client.h"
#include "plugins/plugins.h"
#include "retry_gate.h"
#include "settings_model.h"

namespace plugins::mqtt_session
{

// CA certificate buffer of a session: the largest plugin file with its NUL on a board with MQTT over TLS, one byte
// (never filled) without TLS, where the CA is never read.
inline constexpr std::size_t kCaBytes = board::kFeatures.mqtt_tls ? cfg::kCluPlugFileMaxBytes + 1 : 1;

// Window of the per-minute message counts (one minute).
inline constexpr uint32_t kMinuteMs = 60000;

// Broker settings in effect (copied from config_store on a change).
struct Broker
{
  bool enabled = false;
  bool valid = false;
  bool tls = false;
  mqtt::TlsVerify verify = mqtt::TlsVerify::Bundle;
  uint32_t keepalive_s = 60;
  uint32_t timeout_s = 0; // "no data" time of every input channel (settings mqtt_timeout_s, D-41); 0 = never
  char uri[settings::kMqttUrlMax + 1] = {};
  char user[settings::kMqttUserMax + 1] = {};
  char pass[settings::kMqttPassMax + 1] = {};
  char client_id[settings::kMqttClientIdMax + 1] = {};
  char prefix[cfg::kMqttTopicMax + 1] = {};
  char status_topic[cfg::kMqttTopicMax + 1] = {};
};

// Session part of a working state (PSRAM, owned by the cluio task; the user's state derives from it).
struct Session
{
  Broker broker;
  Broker staged;                   // broker settings just read, compared with `broker` (connection_changed)
  char ca[kCaBytes] = {};
  std::size_t ca_len = 0;          // with the NUL; 0 = no CA
  bool connected = false;
  bool restart = false;            // stop the client, the next loop starts it with the new settings
  // "<prefix>/status" of the running client (last will, "online", "offline"); kept across a settings change (R-5).
  mqtt_model::AvailabilityTopic<cfg::kMqttTopicMax + 1> announced;
  // After a failed start the next try waits cfg::kMqttReconnectMs; never tried = due at once at any uptime (R-1).
  retry_gate::RetryGate start_retry{static_cast<uint32_t>(cfg::kMqttReconnectMs)};
  mqtt_model::RateMeter rx;
  mqtt_model::RateMeter tx;
  mqtt_model::RateMeter rx_min{0, 0, 0, kMinuteMs, false};
  mqtt_model::RateMeter tx_min{0, 0, 0, kMinuteMs, false};
  mqtt_model::FlapMeter flap;
  MqttStatus status;               // built by the cluio task, copied into the user's published view
  uint32_t last_error_ms = 0;
  mqtt::Event event;               // the event being handled (360 B: not on the cluio stack)
};

// Hook a user runs on the settings copy of load_broker() (its own settings), or nullptr.
using SettingsHook = void (*)(const settings::Settings &s);
// Hook a user runs after the client stopped (forgets its own subscriptions), or nullptr.
using StopHook = void (*)();

// Registers the settings listener (MQTT and network groups, plus `extra_bits` of the user) and marks the settings
// changed.  Called once from the user's init().
void init(uint32_t extra_bits);

// True once after a settings change (clears the flag).
bool take_settings_dirty();
// Marks the settings changed (the next step reads them).
void mark_settings_dirty();

// True when the settings switch MQTT on; while off it looks only after a settings change and forgets a refused start.
bool switched_on();

// True when the internal RAM lets a session start (Z-742); `block_bytes` = the largest single block the user's
// session allocates (its working state, the client task stack or the event queue storage).
bool session_room(uint32_t now_ms, uint32_t block_bytes);

// Records whether the user's working state could not be allocated (dashboard "brak pamięci"); returns the previous
// value, so the user logs once per episode.
bool set_no_memory(bool on);

// The user freed its working state: the next session checks the memory again before it allocates anything.
void session_closed();

// Status while no working state exists: low memory, no memory, or the disabled defaults.  Any task.
MqttStatus idle_status();

// Reads the broker settings into `ss.staged` and then `ss.broker` (URL, prefix, CA in CA mode, TLS on the board),
// runs `hook` on the same settings copy; true when a connection parameter changed (the client must restart).
bool load_broker(Session &ss, SettingsHook hook);

// Reads the CA file into the session (nothing without MQTT over TLS on the board).
void load_ca(Session &ss);

// Records a client error for the dashboard; logged when the cause changes.
void note_error(Session &ss, mqtt_model::LastError e, uint32_t now_ms);

// Counts `n` published / received messages (per second, per minute, total).
void count_sent(Session &ss, uint32_t now_ms, uint32_t n);
void count_received(Session &ss, uint32_t now_ms, uint32_t n = 1);

// Stops the client (publishes "offline" first on the topic it announced at its start, not the one of newer settings)
// under the client watchdog stage, then runs `after`.
void stop_marked(Session &ss, StopHook after);

// Decides and performs the next life-cycle step (start, stop with `after`, nothing).
void drive_client(Session &ss, uint32_t now_ms, StopHook after);

// After a connection: counters, "online" (retained) on the status topic announced at the start.
void on_connected(Session &ss, uint32_t now_ms);

// After a disconnection: logged once while it was connected.
void on_disconnected(Session &ss);

// A client error event: classified and recorded.
void on_error(Session &ss, const mqtt::Event &ev, uint32_t now_ms);

// Fills the session fields of `st` (switches, connection, TLS, rates, flapping, dropped events, error age, prefix);
// the rate meters roll their window, so the session is not const.
void fill_status(Session &ss, MqttStatus &st, uint32_t now_ms);

} // namespace plugins::mqtt_session
