// Run-time decisions of the MQTT plugin (mqtt_runtime.h).  Pure logic, part of lib/plugins/mqtt_model.

#include "mqtt_runtime.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <cstring>

#include "target_parse.h"

namespace mqtt_model
{
namespace
{

// esp-mqtt numbers (mqtt_client.h, esp_mqtt_error_type_t / esp_mqtt_connect_return_code_t).
constexpr int kErrTransport = 1;
constexpr int kErrRefused = 2;
constexpr int kErrSubscribe = 3;
constexpr int kRefusedBadUser = 4;
constexpr int kRefusedNotAuthorized = 5;

} // namespace

// Closes every finished window before counting.
void rate_add(RateMeter &m, uint32_t now_ms, uint32_t n)
{
  rate_value(m, now_ms);
  m.count += n;
}

// Rolls the window forward: one finished window keeps its count, more than one means an empty window.
uint32_t rate_value(RateMeter &m, uint32_t now_ms)
{
  if (!m.started)
  {
    m.started = true;
    m.window_start_ms = now_ms;
    return 0;
  }
  const uint32_t window = m.window_ms != 0 ? m.window_ms : 1000;
  const uint32_t elapsed = now_ms - m.window_start_ms;
  if (elapsed >= 2 * window)
  {
    m.last = 0;
    m.count = 0;
    m.window_start_ms = now_ms - (elapsed % window);
  }
  else if (elapsed >= window)
  {
    m.last = m.count;
    m.count = 0;
    m.window_start_ms += window;
  }
  return m.last;
}

// Overwrites the oldest entry once the ring is full.
void flap_connected(FlapMeter &m, uint32_t now_ms)
{
  m.at_ms[m.next] = now_ms;
  m.next = static_cast<uint8_t>((m.next + 1) % kFlapMax);
  if (m.count < kFlapMax)
  {
    ++m.count;
  }
}

// The `connects`-th newest connection is inside the window (wrap-safe age).
bool flap_active(const FlapMeter &m, uint32_t now_ms, uint32_t window_ms, std::size_t connects)
{
  const std::size_t n = connects == 0 ? 1 : (connects > kFlapMax ? kFlapMax : connects);
  if (m.count < n)
  {
    return false;
  }
  const std::size_t idx = (m.next + kFlapMax - n) % kFlapMax;
  return now_ms - m.at_ms[idx] < window_ms;
}

// A message restarts the timeout.
void input_received(InputState &s, uint32_t now_ms)
{
  s.has_value = true;
  s.last_ms = now_ms;
}

// NoData once after the timeout; never while paused.
InputEvent input_tick(InputState &s, uint32_t now_ms, uint32_t timeout_s, bool paused)
{
  if (paused || !s.has_value || timeout_s == 0)
  {
    return InputEvent::None;
  }
  if (now_ms - s.last_ms <= timeout_s * 1000u)
  {
    return InputEvent::None;
  }
  s.has_value = false;
  return InputEvent::NoData;
}

// The window restarts from the resume, not from the last message before the pause.
void input_resume(InputState &s, uint32_t now_ms)
{
  if (s.has_value)
  {
    s.last_ms = now_ms;
  }
}

// Bound, input, not paused.
bool input_takes_message(const Channel &ch, bool bound)
{
  return ch.dir == Dir::In && bound && !ch.paused;
}

// Input, not paused (bound or not).
bool input_records_message(const Channel &ch)
{
  return ch.dir == Dir::In && !ch.paused;
}

// Own or port topic of a subscribing input; "" otherwise.
const char *subscription_topic(const Channel &ch, bool bound, const char *bound_topic)
{
  if (!input_records_message(ch))
  {
    return "";
  }
  if (bound)
  {
    return bound_topic != nullptr ? bound_topic : "";
  }
  return ch.topic;
}

// Port kind for a bound channel, channel type for an unbound one.
Target input_target(const Channel &ch, bool bound, bool port_binary)
{
  if (bound)
  {
    return port_binary ? Target::Binary : Target::Number;
  }
  return ch.type == ChanType::Binary ? Target::Binary : Target::Number;
}

// Gestures only for a bound binary input.
Target gesture_target(const Channel &ch, bool bound, bool port_binary)
{
  return bound && port_binary ? Target::BinaryGesture : input_target(ch, bound, port_binary);
}

// Port range when bound, the whole double range otherwise.
Range input_range(bool bound, Range port_range)
{
  if (bound)
  {
    return port_range;
  }
  return Range{-std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
}

// Bound, input, not paused, without a value.
bool counts_no_data(const Channel &ch, bool bound, const InputState &s)
{
  return ch.dir == Dir::In && bound && !ch.paused && !s.has_value;
}

// New value replaces any pending one.
void delivery_offer(Delivery &d, double value)
{
  d.value = value;
  d.pending = true;
}

// Pending and, for a binary port, changed.
bool delivery_due(const Delivery &d, bool on_change_only)
{
  return d.pending && (!on_change_only || !d.has_last || d.value != d.last);
}

// Remembers what was posted.
void delivery_done(Delivery &d)
{
  d.last = d.value;
  d.has_last = true;
  d.pending = false;
}

// Nothing to post.
void delivery_skip(Delivery &d)
{
  d.pending = false;
}

// The posted edge is the last value; nothing pending.
void delivery_mark(Delivery &d, double value)
{
  d.last = value;
  d.has_last = true;
  d.pending = false;
}

// The last value again, due even for a binary port.
void delivery_replay(Delivery &d)
{
  if (!d.has_last)
  {
    return;
  }
  d.value = d.last;
  d.pending = true;
  d.has_last = false;
}

// NoData of the channel is the loss of the sensor.
SensorReport sensor_tick(SensorLink &l, InputState &s, uint32_t now_ms, uint32_t timeout_s, bool paused)
{
  if (input_tick(s, now_ms, timeout_s, paused) != InputEvent::NoData)
  {
    return SensorReport{};
  }
  return onewire_model::sensor_end(l, true);
}

// A pause ends the data without "lost".
SensorReport sensor_pause(SensorLink &l)
{
  return onewire_model::sensor_end(l, false);
}

// "1" / "0".
void format_binary(bool on, char *out, std::size_t cap)
{
  std::snprintf(out, cap, "%s", on ? "1" : "0");
}

// Two decimals, then the trailing zeros and the dot removed.
void format_number(double value, char *out, std::size_t cap)
{
  if (cap == 0)
  {
    return;
  }
  // Round first so -0.001 does not print as "-0".
  double rounded = std::round(value * 100.0) / 100.0;
  if (rounded == 0.0)
  {
    rounded = 0.0;
  }
  std::snprintf(out, cap, "%.2f", rounded);
  char *dot = std::strchr(out, '.');
  if (dot == nullptr)
  {
    return;
  }
  char *end = out + std::strlen(out) - 1;
  while (end > dot && *end == '0')
  {
    *end-- = '\0';
  }
  if (end == dot)
  {
    *end = '\0';
  }
}

// The plain value text first, then one object level per name of the path around it; a non-finite value is
// refused with `out` empty.
bool format_output(bool binary, double value, const char *field, char *out, std::size_t cap)
{
  if (cap == 0)
  {
    return false;
  }
  out[0] = '\0';
  if (!std::isfinite(value))
  {
    return false;
  }
  char text[kOutTextMax + 1] = {};
  const bool path = field != nullptr && field[0] != '\0';
  if (binary)
  {
    // JSON boolean under a path, "1" / "0" as a plain payload.
    std::snprintf(text, sizeof text, "%s", path ? (value != 0.0 ? "true" : "false") : (value != 0.0 ? "1" : "0"));
  }
  else
  {
    format_number(value, text, sizeof text);
  }
  if (!path)
  {
    if (std::strlen(text) >= cap)
    {
      return false;
    }
    std::memcpy(out, text, std::strlen(text) + 1);
    return true;
  }
  std::size_t len = 0;
  std::size_t levels = 0;
  // Opening part: {"name": for every name of the path.
  for (const char *p = field; *p != '\0';)
  {
    const char *dot = std::strchr(p, '.');
    const std::size_t name_len = dot != nullptr ? static_cast<std::size_t>(dot - p) : std::strlen(p);
    const int n = std::snprintf(out + len, cap - len, "{\"%.*s\":", static_cast<int>(name_len), p);
    if (n < 0 || static_cast<std::size_t>(n) >= cap - len)
    {
      out[0] = '\0';
      return false;
    }
    len += static_cast<std::size_t>(n);
    ++levels;
    p = dot != nullptr ? dot + 1 : p + name_len;
  }
  // The value and one closing brace per level.
  if (len + std::strlen(text) + levels >= cap)
  {
    out[0] = '\0';
    return false;
  }
  std::memcpy(out + len, text, std::strlen(text));
  len += std::strlen(text);
  std::memset(out + len, '}', levels);
  out[len + levels] = '\0';
  return true;
}

// Never while paused; otherwise not sent yet, changed, or forced.
bool output_due(const OutputState &s, const char *payload, bool force, bool paused)
{
  return !paused && (force || !s.sent || std::strcmp(s.last, payload) != 0);
}

// Forgetting the sent payload makes the next check due.
void output_resume(OutputState &s)
{
  s.sent = false;
}

// Remembers the accepted payload.
void output_sent(OutputState &s, const char *payload)
{
  std::snprintf(s.last, sizeof s.last, "%s", payload);
  s.sent = true;
}

// Off, invalid or restart first; then start when possible.
ClientAction client_action(const ClientInputs &in)
{
  if (in.running && (!in.enabled || !in.settings_valid || in.restart))
  {
    return ClientAction::Stop;
  }
  if (!in.running && in.enabled && in.settings_valid && in.network_up)
  {
    return ClientAction::Start;
  }
  return ClientAction::None;
}

namespace
{

// Null-safe text comparison of two connection fields.
bool text_differs(const char *a, const char *b)
{
  return std::strcmp(a != nullptr ? a : "", b != nullptr ? b : "") != 0;
}

} // namespace

// Any connection parameter differs.
bool connection_changed(const ConnectionParams &before, const ConnectionParams &after)
{
  return text_differs(before.uri, after.uri) || text_differs(before.user, after.user) ||
         text_differs(before.pass, after.pass) || text_differs(before.client_id, after.client_id) ||
         text_differs(before.status_topic, after.status_topic) || before.keepalive_s != after.keepalive_s ||
         before.verify != after.verify || before.tls != after.tls;
}

namespace
{

// Cause of a transport error that is not TLS: the name, the port, the silence, else a generic failure.
LastError transport_cause(TransportDetail d)
{
  if (d.dns)
  {
    return LastError::Dns;
  }
  if (d.refused)
  {
    return LastError::PortRefused;
  }
  return d.timeout ? LastError::NoAnswer : LastError::Transport;
}

} // namespace

// esp-mqtt error type and refusal code to the cause.
LastError classify_error(int error_type, int connect_code, bool tls_error, TransportDetail detail)
{
  switch (error_type)
  {
  case kErrTransport:
    return tls_error ? LastError::Tls : transport_cause(detail);
  case kErrRefused:
    return connect_code == kRefusedBadUser || connect_code == kRefusedNotAuthorized ? LastError::Auth
                                                                                    : LastError::Refused;
  case kErrSubscribe:
    return LastError::Subscribe;
  default:
    return LastError::None;
  }
}

// Fixed API text per cause.
const char *last_error_name(LastError error)
{
  switch (error)
  {
  case LastError::None: return "none";
  case LastError::Transport: return "transport";
  case LastError::Tls: return "tls";
  case LastError::Refused: return "refused";
  case LastError::Auth: return "auth";
  case LastError::Subscribe: return "subscribe";
  case LastError::Config: return "config";
  case LastError::CaMissing: return "ca_missing";
  case LastError::NoMemory: return "no_memory";
  case LastError::TlsUnsupported: return "tls_unsupported";
  case LastError::Dns: return "dns";
  case LastError::PortRefused: return "port_refused";
  case LastError::NoAnswer: return "no_answer";
  case LastError::LowMemory: return "low_memory";
  }
  return "?";
}

// Settings error: the TLS refusal of the board first, then the missing CA file.
LastError settings_error(bool enabled, bool tls, bool board_tls, bool ca_missing)
{
  if (!enabled)
  {
    return LastError::None;
  }
  if (tls && !board_tls)
  {
    return LastError::TlsUnsupported;
  }
  return ca_missing ? LastError::CaMissing : LastError::None;
}

// Port kinds of the module list to roles; the supply voltage is a constant reading, not a source.
PortRole port_role(grenton::devices::PortKind kind, grenton::devices::ValueKind value)
{
  using grenton::devices::PortKind;
  using grenton::devices::ValueKind;
  switch (kind)
  {
  case PortKind::In: return PortRole::BinaryIn;
  case PortKind::Out: return PortRole::BinaryOut;
  case PortKind::Value: return value == ValueKind::None || value == ValueKind::Voltage ? PortRole::None
                                                                                       : PortRole::NumberIn;
  case PortKind::ValueOut: return PortRole::NumberOut;
  }
  return PortRole::None;
}

// Input channels feed inputs, output channels read outputs.
bool role_fits(Dir dir, PortRole role)
{
  if (dir == Dir::In)
  {
    return role == PortRole::BinaryIn || role == PortRole::NumberIn;
  }
  return role == PortRole::BinaryOut || role == PortRole::NumberOut;
}

// Auto fits everything; each other type its port roles and value kinds.
bool type_fits(ChanType type, PortRole role, grenton::devices::ValueKind value)
{
  using grenton::devices::ValueKind;
  switch (type)
  {
  case ChanType::Auto: return true;
  case ChanType::Binary: return role == PortRole::BinaryIn || role == PortRole::BinaryOut;
  case ChanType::Temperature: return role == PortRole::NumberIn && value == ValueKind::Temperature;
  case ChanType::Light: return role == PortRole::NumberIn && value == ValueKind::Light;
  case ChanType::Analog: return role == PortRole::NumberIn && value == ValueKind::AnalogIn;
  case ChanType::Number: return role == PortRole::NumberOut;
  }
  return false;
}

// Only targets of this plugin are judged.
plugins::BindingIssue binding_issue(const char *target, PortRole role, const Config &cfg, bool enabled,
                                        grenton::devices::ValueKind value)
{
  if (!plugins::target_in_plugin(target, kPluginId))
  {
    return plugins::BindingIssue::None;
  }
  plugins::TargetParts parts;
  if (plugins::parse_target(target, parts) != plugins::TargetParseError::Ok)
  {
    return plugins::BindingIssue::BadTarget;
  }
  const int i = find_channel(cfg, parts.channel);
  if (i < 0)
  {
    return plugins::BindingIssue::UnknownChannel;
  }
  if (!enabled)
  {
    return plugins::BindingIssue::ChannelDisabled;
  }
  return role_fits(cfg.ch[i].dir, role) && type_fits(cfg.ch[i].type, role, value)
             ? plugins::BindingIssue::None
             : plugins::BindingIssue::KindMismatch;
}

// First port in list order whose target names the channel.
PortLink find_plugin_port(const grenton::devices::OutputModule *modules, uint8_t count, const char *plugin_id,
                          const char *id)
{
  PortLink link;
  for (uint8_t m = 0; m < count && modules != nullptr; ++m)
  {
    for (uint8_t p = 0; p < modules[m].port_count; ++p)
    {
      if (plugins::target_names_channel(modules[m].target[p], plugin_id, id))
      {
        link.found = true;
        link.module = m;
        link.sn = modules[m].sn;
        link.position = p;
        return link;
      }
    }
  }
  return link;
}

// find_plugin_port for an MQTT channel.
PortLink find_channel_port(const grenton::devices::OutputModule *modules, uint8_t count, const char *id)
{
  return find_plugin_port(modules, count, kPluginId, id);
}

// Units of the catalogue value kinds (grenton_devices.h).
const char *value_unit(grenton::devices::ValueKind value)
{
  using grenton::devices::ValueKind;
  switch (value)
  {
  case ValueKind::Temperature: return "°C";
  case ValueKind::Light: return "%";
  case ValueKind::AnalogIn:
  case ValueKind::AnalogOut: return "V";
  case ValueKind::None:
  case ValueKind::Voltage: return "";
  }
  return "";
}

// Any event while there is no window; otherwise only a young one.
bool event_recent(uint32_t count, uint32_t age_s, uint32_t recent_s)
{
  return count > 0 && (recent_s == 0 || age_s < recent_s);
}

// Off, then errors, then warnings.
Level health_level(const HealthInput &in)
{
  if (!in.enabled)
  {
    return Level::Off;
  }
  if (!in.settings_valid || !in.connected)
  {
    return Level::Err;
  }
  if (in.tls_insecure || !in.config_ok || in.no_data > 0 || in.binding_issues > 0 || in.flapping ||
      event_recent(in.decode_errors, in.decode_error_age_s, in.recent_s) ||
      event_recent(in.publish_failed, in.publish_failed_age_s, in.recent_s))
  {
    return Level::Warn;
  }
  return Level::Ok;
}

// Fixed API text per level.
const char *level_name(Level level)
{
  switch (level)
  {
  case Level::Off: return "off";
  case Level::Ok: return "ok";
  case Level::Warn: return "warn";
  case Level::Err: return "err";
  }
  return "?";
}

// Free RAM first (the threshold covers the whole session), then the largest block.
SessionMemory session_memory(uint32_t free_now, uint32_t largest_now, uint32_t start_free, uint32_t block)
{
  if (free_now < start_free)
  {
    return SessionMemory::NoFree;
  }
  return largest_now < block ? SessionMemory::NoBlock : SessionMemory::Fits;
}

// Unsigned difference: correct across the wrap of the millisecond clock.
bool session_check_due(const SessionGate &gate, uint32_t now_ms)
{
  if (!gate.checked)
  {
    return true;
  }
  return gate.last != SessionMemory::Fits && now_ms - gate.last_ms >= gate.period_ms;
}

// A refusal after nothing or after Fits starts an episode; a repeated refusal (either kind) does not.
bool session_record(SessionGate &gate, uint32_t now_ms, SessionMemory result)
{
  const bool starts = result != SessionMemory::Fits && (!gate.checked || gate.last == SessionMemory::Fits);
  gate.checked = true;
  gate.last_ms = now_ms;
  gate.last = result;
  return starts;
}

// Keeps the period.
void session_reset(SessionGate &gate)
{
  gate.checked = false;
  gate.last_ms = 0;
  gate.last = SessionMemory::Fits;
}

// A due check waits for the web request to end; a check that is not due never waits.
GateStep session_gate_step(const SessionGate &gate, uint32_t now_ms, bool busy)
{
  if (!session_check_due(gate, now_ms))
  {
    return GateStep::UseLast;
  }
  return busy ? GateStep::Wait : GateStep::Check;
}

// Later parts first; then a split, empty-topic or too long message is Oversize; everything else is Data.
DataKind data_kind(int topic_len, int data_len, int total_len, int offset, std::size_t topic_max,
                   std::size_t payload_max)
{
  if (offset != 0)
  {
    return DataKind::Continuation;
  }
  if (total_len != data_len || topic_len <= 0 || static_cast<std::size_t>(topic_len) > topic_max || data_len < 0 ||
      static_cast<std::size_t>(data_len) > payload_max)
  {
    return DataKind::Oversize;
  }
  return DataKind::Data;
}

// Length first, then the connection, then the room.
OutboxPost outbox_post_check(std::size_t topic_len, std::size_t payload_len, std::size_t topic_max,
                             std::size_t payload_max, bool connected, std::size_t used, std::size_t cap)
{
  if (topic_len == 0 || topic_len > topic_max || payload_len > payload_max)
  {
    return OutboxPost::TooLong;
  }
  if (!connected)
  {
    return OutboxPost::NotConnected;
  }
  return used >= cap ? OutboxPost::Full : OutboxPost::Ok;
}

} // namespace mqtt_model
