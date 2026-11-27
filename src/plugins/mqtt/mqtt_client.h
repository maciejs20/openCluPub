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
// Data sink (alarm gateway of the gatealarm image, docs/gate-alarm/alarm.md 6.2): with a sink set, every received
// message (its first part) goes to the sink in the client task and only Connected, Disconnected and Error are queued;
// the sink only copies (no parsing, no logging, a bounded lock).
//
// Notifier port (feature notify, platform/docs/contract.md §31): the handler records the ids of acknowledged QoS 1
// messages (MQTT_EVENT_PUBLISHED) in a ring in internal RAM (mqtt_model::AckSet, cfg::kMqttAckSlots), and copies a
// message of the notifier answer topic into a one-message slot (cfg::kNotifyAnswerMax, allocated by start(), freed by
// stop()) before the data sink and the queue, so the alarm gateway's sink never sees answers. The slot and its topic
// are guarded by a mutex the handler only tries (0 ticks); a busy lock, a full slot, a longer or a split answer is
// dropped and counted. Without the feature none of it is linked.
//
// Threads: every function from the cluio task only, except the event handler and the data sink (client task);
// connected(), acked() and dropped_answers() from any task.

#include <cstddef>
#include <cstdint>
#include <string_view>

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

// One received message as the client delivers it to a data sink (valid only during the call).
struct DataView
{
  const char *topic = nullptr;   // not NUL-terminated
  int topic_len = 0;
  const char *payload = nullptr; // not NUL-terminated
  int len = 0;                   // bytes of this part
  bool retain = false;           // retain flag of the PUBLISH
  bool fragmented = false;       // the client split the message (total length differs from this part)
};

// Data sink: called in the client task for the first part of every received message.
using DataSink = void (*)(const DataView &view);

// Sets the data sink (nullptr = Data events are queued as before).  Only while no client runs (before start()).
void set_data_sink(DataSink sink);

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

// True while the client is connected to the broker.  Any task.
bool connected();

// Notifier port: queues a QoS 1, retain false message (written at once like publish()); the message id (> 0), or a
// negative value when refused (no client, not connected, outbox full, socket error).  `topic` at most
// cfg::kMqttTopicMax characters.
int publish_qos1(std::string_view topic, std::string_view payload);

// Notifier port: true when the broker acknowledged message `id` (one of the last cfg::kMqttAckSlots).  Any task.
bool acked(int id);

// Notifier port: the topic whose messages go to the answer slot ("" or nullptr = none).  Ignored without a client
// (the owner sets it again after every connect).  false when it is longer than cfg::kMqttTopicMax or the slot lock
// stayed busy.
bool set_answer_topic(const char *topic);

// Notifier port: moves the waiting answer into `buf` (`capacity` >= cfg::kNotifyAnswerMax); its length, or -1 when
// none waits, the lock is busy or there is no client.
int take_answer(char *buf, std::size_t capacity);

// Notifier answers dropped (slot full or busy, too long, split) since the boot.  Any task.
uint32_t dropped_answers();

} // namespace plugins::mqtt
