#pragma once

// esp-mqtt client of the MQTT plugin (docs/clu-plugins.md 12.5).  Internal to the plugins module.
//
// esp-mqtt cannot work in steps: esp_mqtt_client_start() creates its own task (cfg::kTaskMqttClient)
// that connects, reconnects and runs the TLS handshake.  Its event handler runs in that task and only
// copies the event into a queue (PSRAM first); the cluio task takes the events and does the work
// (CLAUDE.md §2).  Subscribing and publishing are called from the cluio task and write to the socket at once
// (each bounded by cfg::kMqttNetworkTimeoutMs).  Messages are not enqueued: esp-mqtt sends one queued message per
// pass of its task, which waits up to 1 s for incoming data in between (MQTT_POLL_READ_TIMEOUT_MS), so queued
// messages left at 1 per second (live test 0.3.24, M01).
//
// TLS: "mqtts://" verifies the broker with the ESP-IDF certificate bundle, with an own CA (PEM), or
// not at all (mode "none": the attach hook sets MBEDTLS_SSL_VERIFY_NONE).  mbedTLS takes its memory
// from PSRAM first (set once before the first TLS client).
//
// Memory (Z-742): the event queue, the client, its buffers (board limits mqtt_in/out_buffer_bytes) and its task stack
// (board stack table) exist only from start() to stop(); stop() frees them in the reverse order of start(), so a
// switched-off plugin leaves no block behind that would split the free heap.
//
// Threads: every function from the cluio task only, except the event handler (client task).

#include <cstddef>
#include <cstdint>

#include "app/app_config.h"
#include "mqtt_runtime.h"

namespace plugins::mqtt
{

enum class EventKind : uint8_t
{
  Connected = 0,
  Disconnected,
  Data,      // a whole message that fits the limits
  Oversize,  // a message with a longer topic or payload, or split by the client: dropped, counted
  Error,     // see err_type / connect_code / tls_error
};

// One event copied by the handler (about 360 B; the queue is in PSRAM first).
struct Event
{
  EventKind kind = EventKind::Error;
  uint8_t err_type = 0;      // esp_mqtt_error_type_t
  uint8_t connect_code = 0;  // esp_mqtt_connect_return_code_t
  bool tls_error = false;    // esp-tls stack error or certificate flags set
  mqtt_model::TransportDetail transport; // transport error: name not resolved, connection refused, no answer
  uint16_t data_len = 0;
  char topic[cfg::kMqttTopicMax + 1] = {};
  char data[cfg::kMqttPayloadMax] = {};
};

// Server certificate check of "mqtts://".
enum class TlsVerify : uint8_t
{
  Bundle = 0, // ESP-IDF certificate bundle
  Ca,         // own CA (PEM)
  None,       // no check (warning on the dashboard)
};

// What the client is started with.  The strings are copied by esp-mqtt except `ca_pem`, which must
// stay valid while the client runs.
struct StartConfig
{
  const char *uri = nullptr;          // "mqtt://host:port" / "mqtts://host:port"
  const char *user = nullptr;         // nullptr or "" = no user and no password
  const char *pass = nullptr;
  const char *client_id = nullptr;
  const char *lwt_topic = nullptr;    // "<prefix>/status"
  uint32_t keepalive_s = 60;
  bool tls = false;
  TlsVerify verify = TlsVerify::Bundle;
  const char *ca_pem = nullptr;       // NUL-terminated PEM (mode Ca)
  std::size_t ca_len = 0;             // with the NUL
};

// Result of start().
enum class StartResult : uint8_t
{
  Ok = 0,
  NoMemory, // the event queue or the client could not be allocated
  Config,   // esp-mqtt refused the configuration or the start
};

// Creates the event queue and starts a client (Config when one is already running).
StartResult start(const StartConfig &config);

// Publishes "offline" (retained, QoS 1) on `status_topic` while connected, then stops and destroys the
// client, then deletes the event queue.  Each step is bounded by cfg::kMqttNetworkTimeoutMs.  No-op without a client.
void stop(const char *status_topic);

// True while a client exists (started and not stopped).
bool running();

// Takes one event; false when none waits.
bool take(Event &out);

// Subscribes `topic` with `qos`; false when the client refused it (not connected, network error).
bool subscribe(const char *topic, int qos);

// Unsubscribes `topic`; false when the client refused it.
bool unsubscribe(const char *topic);

// Writes a message to the broker at once (QoS 0: to the socket; QoS 1: also kept in the outbox until acknowledged).
// false = refused (no client, not connected, socket error; the client then reconnects by itself).
bool publish(const char *topic, const char *payload, int qos, bool retain);

// Events lost because the queue was full, since the start.  Any task.
uint32_t dropped_events();

} // namespace plugins::mqtt
