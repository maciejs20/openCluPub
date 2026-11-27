#pragma once

// Run-time decisions of the MQTT plugin (docs/clu-plugins.md 12.5-12.7), kept free of the client
// library so they run in a native test:
//   - messages per second (and per minute) in each direction (RateMeter),
//   - repeated connections in a short time (FlapMeter: the broker keeps dropping openClu),
//   - "no data" of an input channel after its timeout (InputState), and the pause of a channel,
//   - the loss and return of a 1-Wire sensor fed by an input channel (sensor_tick, sensor_pause),
//   - when an output channel publishes and the payload text, plain or JSON (OutputState, format_*),
//   - what the client should do next (client_action),
//   - whether a queued gateway command is sent or dropped after a reconnection (outbox_take),
//   - the cause of a client error (classify_error),
//   - the longest MQTT frames and whether a session may start in the free RAM (session_memory, SessionGate),
//   - which module ports a channel may be bound to (port_role, type_fits, binding_issue) and which port
//     names a channel (find_channel_port),
//   - the changes of a new channel file (config_diff in mqtt_config.h),
//   - the dashboard level of the plugin (health_level).
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <cstddef>
#include <cstdint>

#include "channel_binding.h"
#include "grenton_devices.h"
#include "mqtt_config.h"
#include "mqtt_payload.h"
#include "sensor_link.h"

namespace mqtt_model
{

// --- Messages per second ---

// Counts messages in whole windows of `window_ms` (one second unless set, one minute for the per-minute
// counts); rate_value() is the count of the last finished window.
struct RateMeter
{
  uint32_t window_start_ms = 0;
  uint32_t count = 0;    // messages in the current window
  uint32_t last = 0;     // messages in the last finished window
  uint32_t window_ms = 1000;
  bool started = false;
};

// Adds `n` messages at `now_ms`.
void rate_add(RateMeter &m, uint32_t now_ms, uint32_t n);

// Messages per window at `now_ms`: the last finished window; 0 when a whole window passed without one.
uint32_t rate_value(RateMeter &m, uint32_t now_ms);

// --- Repeated connections ---

// Most connections a FlapMeter remembers.
constexpr std::size_t kFlapMax = 8;

// Times of the last connections (a ring), to see a broker that keeps dropping openClu (e.g. a second
// client with the same client id takes the session over and openClu takes it back a few seconds later).
struct FlapMeter
{
  uint32_t at_ms[kFlapMax] = {};
  uint8_t count = 0; // remembered connections (at most kFlapMax)
  uint8_t next = 0;  // ring position of the next one
};

// A connection was made at `now_ms`.
void flap_connected(FlapMeter &m, uint32_t now_ms);

// True when at least `connects` connections (1..kFlapMax; more is taken as kFlapMax) were made within the last
// `window_ms` before `now_ms`.
bool flap_active(const FlapMeter &m, uint32_t now_ms, uint32_t window_ms, std::size_t connects);

// --- Input channel: "no data" ---

struct InputState
{
  bool has_value = false;  // a valid message arrived since the start (or since the last "no data")
  uint32_t last_ms = 0;    // time of the last valid message
};

// What a tick of an input channel decided.
enum class InputEvent : uint8_t
{
  None = 0,
  NoData, // the timeout passed: the port goes to "no data" (once)
};

// A valid message arrived at `now_ms`.
void input_received(InputState &s, uint32_t now_ms);

// Checks the timeout at `now_ms`.  `timeout_s` 0 = never.  NoData once when more than `timeout_s`
// seconds passed since the last valid message (exactly `timeout_s` is still data); afterwards the
// state has no value until the next message.  A paused channel never times out (None, state unchanged).
InputEvent input_tick(InputState &s, uint32_t now_ms, uint32_t timeout_s, bool paused = false);

// A paused input channel was resumed at `now_ms`: a channel with a value starts a whole new timeout
// window (the time it was paused does not count); one without a value stays without data.
void input_resume(InputState &s, uint32_t now_ms);

// True when a message on the topic of channel `ch` is taken: an input channel, bound to a port, not
// paused (a paused input ignores its messages).
bool input_takes_message(const Channel &ch, bool bound);

// True when a message on the topic of channel `ch` is recorded as its last value (shown on the page):
// every input channel that is not paused, bound to a port or not (only a bound one also drives its port,
// input_takes_message).
bool input_records_message(const Channel &ch);

// Topic input channel `ch` is subscribed to: "" for an output or a paused input; `bound_topic` (own
// topic or the port default, chosen when binding) for a bound input; the own topic for an unbound input
// ("" when it has none: the default topic needs a port).
const char *subscription_topic(const Channel &ch, bool bound, const char *bound_topic);

// How a message of input channel `ch` is decoded: a bound channel by its port (`port_binary` = DIN), an
// unbound one by its type (Binary = on/off, every other type a number).
Target input_target(const Channel &ch, bool bound, bool port_binary);

// Target of a message of input channel `ch` with the press gestures (mqtt_gesture.h): BinaryGesture for a channel
// bound to a binary input (`port_binary`), otherwise input_target().
Target gesture_target(const Channel &ch, bool bound, bool port_binary);

// Range a number of input channel is checked against: the bound port's range, none (any finite number) for an
// unbound channel, which has no port and keeps the value only as its last value (operator's board 0.1.265:
// `{"temp":30.3}` was refused as out_of_range against the empty range of an unbound channel).
Range input_range(bool bound, Range port_range);

// True when channel `ch` counts as "no data" on the dashboard: a bound input, not paused, without a
// valid value (never received or timed out).
bool counts_no_data(const Channel &ch, bool bound, const InputState &s);

// --- Input channel: handing the value to the module port ---

// The value of an input channel on its way to the grenton task.  A DIN port takes a value only when
// it changes (a repeated "1" is no new edge); a value port takes every message (the module reports
// each measurement).  A value the queue refused stays pending; a newer one replaces it.  After Lua is
// loaded again the last value is handed over once more (the objects start from their CLU start
// values).
struct Delivery
{
  bool pending = false;  // `value` waits to be posted
  bool has_last = false; // `last` was posted
  double value = 0;
  double last = 0;
};

// A decoded value arrived.
void delivery_offer(Delivery &d, double value);

// True when the pending value has to be posted: pending and (every message, never posted, or
// changed).  A pending value that is not due is dropped by delivery_skip().
bool delivery_due(const Delivery &d, bool on_change_only);

// The pending value was posted.
void delivery_done(Delivery &d);

// The pending value is not due (unchanged binary value): nothing waits any more.
void delivery_skip(Delivery &d);

// Lua was loaded again: the last posted value becomes pending and due once more.
void delivery_replay(Delivery &d);

// A gesture edge posted `value` to the port outside the delivery: it becomes the last posted value and any pending
// value is dropped (a level message compares with the real port level).
void delivery_mark(Delivery &d, double value);

// --- Input channel feeding a 1-Wire sensor object (ONEW_SENSOR) ---

// An input channel bound to the temperature port of a ONE_WIRE sensor module reports the connection of the
// sensor object like the bus plugin (onewire_model::SensorLink, docs/clu-plugins.md 13.7): its "no data"
// timeout is the loss of the sensor, a pause of the channel ends the data too, the next valid message after
// either connects the object again.
using onewire_model::SensorLink;
using onewire_model::SensorReport;

// Timeout of the channel at `now_ms` (input_tick with the same arguments): a NoData ends the data as a loss
// (onewire_model::sensor_end), so a connected object gets the disconnect report once.
SensorReport sensor_tick(SensorLink &l, InputState &s, uint32_t now_ms, uint32_t timeout_s, bool paused);

// The channel was paused: the data ends (the disconnect report when connected); the sensor counts as
// paused, not lost.  Its timeout window starts again at the resume (input_resume); the next valid message
// after it connects the object again.
SensorReport sensor_pause(SensorLink &l);

// --- Output channel: publish on change ---

// Longest value text of an output (a number like "-1234.56").
constexpr std::size_t kOutTextMax = 23;

// Longest payload of an output with a JSON field path of at most `field_max` characters (format_output):
// the most levels the path can have is (field_max + 1) / 2 one-character names, and each level adds
// `{"` `":` and `}` (5 characters) to its name; the value is at most kOutTextMax ("false" is shorter).
// With k levels the names have at most field_max - (k - 1) characters, so the payload is at most
// 5k + field_max - k + 1 + kOutTextMax, largest at the most levels.
constexpr std::size_t out_payload_max(std::size_t field_max)
{
  return 4 * ((field_max + 1) / 2) + field_max + 1 + kOutTextMax;
}

// Payload bound of the structure (any path within kFieldCap).
constexpr std::size_t kOutPayloadMax = out_payload_max(kFieldCap);

struct OutputState
{
  bool sent = false;                  // `last` was handed to the client
  char last[kOutPayloadMax + 1] = {}; // the payload last handed to the client
};

// Payload of a binary output: "1" or "0".
void format_binary(bool on, char *out, std::size_t cap);

// Payload of a value output: at most two decimals without trailing zeros ("5", "2.5", "3.33",
// "-0.5"); -0 is written "0".
void format_number(double value, char *out, std::size_t cap);

// Payload of an output channel with the JSON field path `field` (output field, mqtt_config.h) into `out`
// (`cap` bytes with the NUL).  Empty path: the plain payload, format_binary() or format_number().  With
// a path each of its names is one object level and the value is a JSON boolean (binary: true / false)
// or a JSON number (format_number): "state" -> {"state":true}, "relay.state" -> {"relay":{"state":true}}.
// Returns false (and `out` empty) when it does not fit in `cap` or `value` is not finite (NaN, inf: no valid
// number, invalid JSON under a path).
bool format_output(bool binary, double value, const char *field, char *out, std::size_t cap);

// True when `payload` has to be published: never sent, different from the last one, or `force`
// (after a (re)connect, so the broker has the current state).  A paused channel publishes nothing.
bool output_due(const OutputState &s, const char *payload, bool force, bool paused = false);

// A paused output channel was resumed: the next check publishes the current value once, even when it
// equals the last payload sent.
void output_resume(OutputState &s);

// The client accepted `payload`.
void output_sent(OutputState &s, const char *payload);

// --- Client life cycle ---

struct ClientInputs
{
  bool enabled = false;           // settings: MQTT on
  bool settings_valid = false;    // URL parsed, CA present when the CA mode needs it
  bool network_up = false;        // net::status(): connected as a station
  bool running = false;           // the client was started and not stopped
  bool restart = false;           // broker settings or the CA changed since the start
};

enum class ClientAction : uint8_t
{
  None = 0,
  Start,   // create and start the client
  Stop,    // stop and destroy it
};

// Decides the next step: Stop when the plugin is off, the settings are invalid or a restart is due;
// Start when it is on, valid, not running and the network is up.  A running client stays when the
// network drops: the client reconnects by itself.
ClientAction client_action(const ClientInputs &in);

// Connection parameters of the broker settings: a change of any of them needs a client restart.  The
// "no data" time (mqtt_timeout_s) and the channels are not among them: they apply to a running client.
struct ConnectionParams
{
  const char *uri = "";
  const char *user = "";
  const char *pass = "";
  const char *client_id = "";
  const char *status_topic = ""; // last will and "online" topic (from the prefix)
  uint32_t keepalive_s = 0;
  uint8_t verify = 0;            // TLS verification mode (mqtt::TlsVerify as a number)
  bool tls = false;
};

// True when the client must restart because a connection parameter differs between `before` and
// `after`.  The on/off switch is not a parameter: client_action stops or starts the client for it.
bool connection_changed(const ConnectionParams &before, const ConnectionParams &after);

// --- Client memory (Z-742) ---

// Bytes of the MQTT remaining-length field for a frame body of `n` bytes (1 to 4, MQTT 3.1.1 2.2.3).
constexpr std::size_t remaining_length_bytes(std::size_t n)
{
  return n < 128u ? 1u : (n < 16384u ? 2u : (n < 2097152u ? 3u : 4u));
}

// Bytes of the longest PUBLISH frame with a topic of `topic_max` and a payload of `payload_max` bytes at QoS 1 or 2:
// fixed header byte and remaining length, the topic with its 2-byte length, the 2-byte packet id and the payload.
constexpr std::size_t publish_frame_max(std::size_t topic_max, std::size_t payload_max)
{
  const std::size_t body = 2u + topic_max + 2u + payload_max;
  return 1u + remaining_length_bytes(body) + body;
}

// Bytes of the longest CONNECT frame of MQTT 3.1.1 with every string at its longest: the variable header (protocol
// name "MQTT" with its length, level, flags, keep alive: 10 bytes), the client id, the last will topic and message,
// the user and the password, each with its 2-byte length.
constexpr std::size_t connect_frame_max(std::size_t client_id_max, std::size_t will_topic_max, std::size_t will_msg_len,
                                        std::size_t user_max, std::size_t pass_max)
{
  const std::size_t body = 10u + (2u + client_id_max) + (2u + will_topic_max) + (2u + will_msg_len) +
                           (2u + user_max) + (2u + pass_max);
  return 1u + remaining_length_bytes(body) + body;
}

// What a received esp-mqtt data event is (data_kind).
enum class DataKind : uint8_t
{
  Data = 0,     // the first and only part of a message whose topic and payload fit the limits: copy it
  Oversize,     // a longer topic or payload, an empty topic, or a message the client split into parts: drop, count
  Continuation, // a later part of a split message: ignore (its first part already counted it as Oversize)
};

// Decides a data event of esp-mqtt (MQTT_EVENT_DATA): `topic_len` and `data_len` of this part, `total_len` of the
// whole message, `offset` of this part in it (current_data_offset).  A message is fragmented when total_len differs
// from data_len; the limits are the caller's (the plugin 96/256 B, the alarm gateway 172/1024 B).
DataKind data_kind(int topic_len, int data_len, int total_len, int offset, std::size_t topic_max,
                   std::size_t payload_max);

// Result of a command post to the alarm gateway's outbox (outbox_post_check).
enum class OutboxPost : uint8_t
{
  Ok = 0,
  TooLong,      // empty or too long topic, or too long payload
  NotConnected, // the broker is not connected: a command is never kept for later
  Full,         // every outbox entry is taken
};

// Decides a command post: topic 1..`topic_max` bytes, payload at most `payload_max` bytes, broker connected, `used`
// of `cap` entries taken.
OutboxPost outbox_post_check(std::size_t topic_len, std::size_t payload_len, std::size_t topic_max,
                             std::size_t payload_max, bool connected, std::size_t used, std::size_t cap);

// What the gateway does with the oldest queued command (R-6).
enum class OutboxTake : uint8_t
{
  None = 0, // nothing queued
  Drop,     // queued under an earlier connection: never sent on a later one
  Send,     // queued under the current connection: publish it
};

// Decides the oldest of `count` queued commands, posted under connection generation `entry_gen`, while the current
// generation is `gen` (raised at every disconnection).
constexpr OutboxTake outbox_take(std::size_t count, uint32_t entry_gen, uint32_t gen)
{
  if (count == 0)
  {
    return OutboxTake::None;
  }
  return entry_gen == gen ? OutboxTake::Send : OutboxTake::Drop;
}

// Result of the memory check before an MQTT session starts.
enum class SessionMemory : uint8_t
{
  Fits = 0, // the session may start
  NoFree,   // internal free RAM below the start threshold of the board
  NoBlock,  // free RAM enough, but no free block for the largest block of the session
};

// Decides whether a session may start: internal free RAM `free_now` at least the board threshold `start_free` (the
// session, the low-memory floor and the web replies that run meanwhile), then the largest free block `largest_now`
// at least the largest block of the session `block`.
SessionMemory session_memory(uint32_t free_now, uint32_t largest_now, uint32_t start_free, uint32_t block);

// Repeated memory check of a switched-on plugin whose session was refused: checked at once after a reset, then once
// every `period_ms` while refused, so a busy heap is not read on every loop.  Owned by one task.
struct SessionGate
{
  uint32_t period_ms = 0;
  bool checked = false;                         // a result is stored (false after reset)
  uint32_t last_ms = 0;                         // time of the stored result
  SessionMemory last = SessionMemory::Fits;     // stored result
};

// True when the gate wants a new check at `now_ms`: never checked since the reset, or refused at least `period_ms`
// ago.  A stored Fits is not checked again (the session starts on it).
bool session_check_due(const SessionGate &gate, uint32_t now_ms);

// Stores `result` taken at `now_ms`; true when it starts a refusal (no result before, or Fits before), so the caller
// logs a refusal once per episode.
bool session_record(SessionGate &gate, uint32_t now_ms, SessionMemory result);

// Forgets the stored result (MQTT switched off, or the session started and ended): the next start checks at once.
void session_reset(SessionGate &gate);

// What the start check does on one loop pass (Z-742).
enum class GateStep : uint8_t
{
  Check = 0, // read the free RAM now and store the result
  UseLast,   // not due: the stored result decides (a stored Fits starts the session)
  Wait,      // due, but a web request runs (its reply blocks would be read as missing room): no check, no start, no
             // stored result; the next pass asks again
};

// The step at `now_ms` while `busy` (a web request runs, core/mem_busy): Check or Wait when session_check_due(), else
// UseLast.
GateStep session_gate_step(const SessionGate &gate, uint32_t now_ms, bool busy);

// --- Client errors ---

enum class LastError : uint8_t
{
  None = 0,
  Transport,    // TCP: another transport failure (connection reset or lost, socket error)
  Tls,          // TLS handshake or certificate check failed
  Refused,      // the broker refused the connection (protocol, id, unavailable)
  Auth,         // the broker refused the user or password
  Subscribe,    // a subscription was refused
  Config,       // the client could not be created from the settings
  CaMissing,    // CA mode without a CA file
  NoMemory,     // no memory for the client or its buffers
  TlsUnsupported, // "mqtts://" on a board whose firmware has no MQTT TLS (board feature mqtt_tls off)
  Dns,          // TCP: the broker name could not be resolved
  PortRefused,  // TCP: the host answered, but nothing listens on the port (connection refused)
  NoAnswer,     // TCP: no answer from the host within the timeout (wrong address, host down, firewall)
  LowMemory,    // the session was not started: internal free RAM below the board's start threshold (Z-742)
};

// What the socket layer said about a transport error, translated by the caller from the esp-tls / errno codes
// (the library sees no ESP-IDF header).
struct TransportDetail
{
  bool dns = false;     // the host name could not be resolved
  bool refused = false; // the connection was refused (ECONNREFUSED)
  bool timeout = false; // no answer: connect timeout, ETIMEDOUT or EHOSTUNREACH
};

// Error type and refusal code are the numbers of esp-mqtt (esp_mqtt_error_type_t 1 TCP transport,
// 2 connection refused, 3 subscribe failed; esp_mqtt_connect_return_code_t 4 bad user name,
// 5 not authorized).  `tls_error` is true when the transport error came from TLS (esp-tls stack
// error or certificate flags not 0).  A transport error that is not TLS is told apart by `detail`: Dns, then
// PortRefused, then NoAnswer, else Transport.
LastError classify_error(int error_type, int connect_code, bool tls_error, TransportDetail detail = {});

// Error of broker settings that cannot connect: TlsUnsupported for "mqtts://" on a board without MQTT TLS
// (`tls` and not `board_tls`), else CaMissing for CA mode without a CA file (`ca_missing`), else None.  None while
// MQTT is off (`enabled` false).
LastError settings_error(bool enabled, bool tls, bool board_tls, bool ca_missing);

// API text ("none", "transport", "tls", "refused", "auth", "subscribe", "config", "ca_missing",
// "no_memory", "tls_unsupported", "dns", "port_refused", "no_answer", "low_memory").
const char *last_error_name(LastError error);

// --- Bindings ---

// What a module port is for an MQTT channel.
enum class PortRole : uint8_t
{
  None = 0,  // not bindable (supply voltage)
  BinaryIn,  // DIN
  NumberIn,  // AnalogIN, ONEW_SENSOR, PANELSENSTEMP, PANELSENSLIGHT
  BinaryOut, // DOUT
  NumberOut, // AnalogOUT
};

// Role of a port of kind `kind` with value kind `value` (devices::port_at / value_info).
PortRole port_role(grenton::devices::PortKind kind, grenton::devices::ValueKind value);

// True when a channel of direction `dir` may be bound to a port of role `role`.
bool role_fits(Dir dir, PortRole role);

// True when a channel of type `type` fits a port of role `role` with value kind `value`: auto fits every
// role; binary a DIN or DOUT; temperature a temperature port, light a light port, analog an AnalogIN;
// number an AnalogOUT.  The direction is checked by role_fits().
bool type_fits(ChanType type, PortRole role, grenton::devices::ValueKind value);

// Irregularity of a port binding `target` against the MQTT channels `cfg`: None when the target names
// another plugin, a screen element or nothing; otherwise the binding_issue of lib/plugins/plugins_model
// (BadTarget, UnknownChannel, ChannelDisabled when the plugin is off, KindMismatch when the direction or
// the channel type does not fit the port of role `role` and value kind `value`).
plugins::BindingIssue binding_issue(const char *target, PortRole role, const Config &cfg, bool enabled,
                                        grenton::devices::ValueKind value = grenton::devices::ValueKind::None);

// Port that names a channel ("mqtt/<id>" as its target) in a module list.
struct PortLink
{
  bool found = false;
  uint8_t module = 0;   // index in the list
  uint32_t sn = 0;
  uint8_t position = 0; // port position in the type's port list (devices::port_at)
};

// First port of `modules` (`count` entries) whose target names channel `id`, whatever its kind (the
// "podpięty?" column also shows a port that does not fit).  found false when no port names it.
PortLink find_channel_port(const grenton::devices::OutputModule *modules, uint8_t count, const char *id);

// The same lookup for channel `id` of plugin `plugin_id` ("<plugin_id>/<id>"; the Modbus plugin uses it too).
PortLink find_plugin_port(const grenton::devices::OutputModule *modules, uint8_t count, const char *plugin_id,
                          const char *id);

// Unit of a value kind for the page: "°C" temperature, "%" light, "V" AnalogIN / AnalogOUT, "" otherwise.
const char *value_unit(grenton::devices::ValueKind value);

// --- Dashboard ---

enum class Level : uint8_t
{
  Off = 0, // disabled in the settings
  Ok,
  Warn,    // working with an irregularity
  Err,     // enabled but not working
};

struct HealthInput
{
  bool enabled = false;
  bool settings_valid = false;
  bool connected = false;
  bool tls_insecure = false;      // mqtts with "do not verify the certificate"
  bool config_ok = true;          // /plugins/mqtt.json read (or missing = no channels)
  uint16_t no_data = 0;           // input channels in "no data"
  uint16_t binding_issues = 0;
  uint32_t decode_errors = 0;     // rejected payloads since the start
  uint32_t publish_failed = 0;    // outputs the client refused since the start
  uint32_t decode_error_age_s = 0;  // seconds since the last rejected payload
  uint32_t publish_failed_age_s = 0; // seconds since the last refused publish
  uint32_t recent_s = 0;          // a rejection or refusal older than this no longer counts (0 = always counts)
  bool flapping = false;          // the broker keeps dropping the connection (flap_active)
};

// True when `count` events happened and the last one is younger than `recent_s` seconds (`age_s`); with
// `recent_s` 0 every event counts.
bool event_recent(uint32_t count, uint32_t age_s, uint32_t recent_s);

// Off when disabled; Err when enabled but the settings are invalid or there is no connection; Warn
// when connected with an irregularity (TLS not verified, a channel file problem, no data, a binding
// issue, a recent rejected payload or refused publish (event_recent), repeated connections); Ok otherwise.
Level health_level(const HealthInput &in);

// API text of a level ("off", "ok", "warn", "err").
const char *level_name(Level level);

} // namespace mqtt_model
