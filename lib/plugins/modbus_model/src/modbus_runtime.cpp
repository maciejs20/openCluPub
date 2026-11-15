// Run-time decisions of the Modbus plugin (modbus_runtime.h).  Pure logic, part of lib/plugins/modbus_model.

#include "modbus_runtime.h"

#include <cmath>
#include <cstring>

#include "output_policy.h"
#include "target_parse.h"

namespace modbus_model
{
namespace
{

using grenton::devices::ValueKind;
using modbus_rtu::Function;
using modbus_rtu::RegisterType;

// Shortest "no data" time of an input channel and the factor of its period: specified rule max(3 x period, 10 s) of
// docs/clu-plugins.md ("No data", 0.2.55); 3 periods tolerate two lost answers, 10 s keeps fast channels from
// flickering.  No measurement recorded (Z-933).
constexpr uint32_t kNoDataMinMs = 10000;
constexpr uint32_t kNoDataPeriods = 3;
// Bytes of one register on the wire.
constexpr uint8_t kRegisterBytes = 2;
// Most registers of a value (64 bits).
constexpr uint8_t kMaxValueRegisters = 4;

// True when `now` is at least `ms` after `since` on the wrapping millisecond clock.
bool elapsed(uint32_t now, uint32_t since, uint32_t ms)
{
  return now - since >= ms;
}

} // namespace

// Table of the header comment.
bool reg_fits(RegisterType t, PortRole role, ValueKind value)
{
  const bool analog_in = role == PortRole::NumberIn && value == ValueKind::AnalogIn;
  const bool analog_out = role == PortRole::NumberOut && value == ValueKind::AnalogOut;
  switch (t)
  {
  case RegisterType::Coils: return role == PortRole::BinaryIn || role == PortRole::BinaryOut;
  case RegisterType::DiscreteInputs: return role == PortRole::BinaryIn;
  case RegisterType::HoldingRegisters:
    return role == PortRole::BinaryIn || role == PortRole::BinaryOut || analog_in || analog_out;
  case RegisterType::InputRegisters: return role == PortRole::BinaryIn || analog_in;
  }
  return false;
}

// DOUT and AnalogOUT.
bool port_is_output(PortRole role)
{
  return role == PortRole::BinaryOut || role == PortRole::NumberOut;
}

// Own targets only; syntax, channel, then the register type against the port.
plugins::BindingIssue binding_issue(const char *target, PortRole role, ValueKind value, const Config &cfg)
{
  if (target == nullptr || !plugins::target_in_plugin(target, kPluginId))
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
  return reg_fits(cfg.ch[i].reg_type, role, value) ? plugins::BindingIssue::None
                                                   : plugins::BindingIssue::KindMismatch;
}

// Coils and discrete inputs.
bool is_bit(RegisterType t)
{
  return t == RegisterType::Coils || t == RegisterType::DiscreteInputs;
}

// One read per channel; the function code follows the register type.
void build_read(const Channel &ch, modbus_rtu::Request &out)
{
  out = modbus_rtu::Request{};
  out.unit = ch.dev;
  out.address = ch.reg;
  switch (ch.reg_type)
  {
  case RegisterType::Coils: out.fc = Function::ReadCoils; break;
  case RegisterType::DiscreteInputs: out.fc = Function::ReadDiscreteInputs; break;
  case RegisterType::HoldingRegisters: out.fc = Function::ReadHoldingRegisters; break;
  case RegisterType::InputRegisters: out.fc = Function::ReadInputRegisters; break;
  }
  out.count = is_bit(ch.reg_type) ? 1 : modbus_rtu::register_count(ch.format.width_bits);
}

// A bit field of a holding register value.
bool needs_current(const Channel &ch)
{
  return ch.reg_type == RegisterType::HoldingRegisters && ch.format.field_width > 0;
}

// Registers of the response in wire order, then the codec's word order.
uint64_t response_raw(const Channel &ch, const modbus_rtu::Response &r)
{
  if (is_bit(ch.reg_type))
  {
    return 0;
  }
  const uint8_t n = modbus_rtu::register_count(ch.format.width_bits);
  if (n == 0 || r.bytes < n * kRegisterBytes)
  {
    return 0;
  }
  uint16_t regs[kMaxValueRegisters] = {};
  for (uint8_t k = 0; k < n; ++k)
  {
    regs[k] = modbus_rtu::response_register(r, k);
  }
  return modbus_rtu::registers_to_raw(regs, ch.format);
}

// FC 5 for a coil; FC 6 / FC 16 for holding registers; nothing for the read-only types or a non-finite value
// (the shared codec would write NaN / inf into a float register; a coil would read NaN as ON).
bool build_write(const Channel &ch, double value, uint64_t current, modbus_rtu::Request &out)
{
  out = modbus_rtu::Request{};
  out.unit = ch.dev;
  out.address = ch.reg;
  if (!std::isfinite(value))
  {
    return false;
  }
  if (ch.reg_type == RegisterType::Coils)
  {
    out.fc = Function::WriteSingleCoil;
    out.count = 1;
    modbus_rtu::set_coil(out, 0, value != 0.0);
    return true;
  }
  if (ch.reg_type != RegisterType::HoldingRegisters)
  {
    return false;
  }
  uint16_t regs[kMaxValueRegisters] = {};
  if (!modbus_rtu::encode(value, ch.format, current, regs))
  {
    return false;
  }
  const uint8_t n = modbus_rtu::register_count(ch.format.width_bits);
  out.fc = n == 1 ? Function::WriteSingleRegister : Function::WriteMultipleRegisters;
  out.count = n;
  for (uint8_t k = 0; k < n; ++k)
  {
    modbus_rtu::set_register(out, k, regs[k]);
  }
  return true;
}

// Bit, or the registers through the codec.
bool decode_read(const Channel &ch, const modbus_rtu::Response &r, double &out)
{
  if (is_bit(ch.reg_type))
  {
    if (r.bytes < 1)
    {
      return false;
    }
    out = modbus_rtu::response_bit(r, 0) ? 1.0 : 0.0;
    return true;
  }
  const uint8_t n = modbus_rtu::register_count(ch.format.width_bits);
  if (n == 0 || r.bytes < n * kRegisterBytes)
  {
    return false;
  }
  uint16_t regs[kMaxValueRegisters] = {};
  for (uint8_t k = 0; k < n; ++k)
  {
    regs[k] = modbus_rtu::response_register(r, k);
  }
  return modbus_rtu::decode(regs, ch.format, out);
}

// Non-finite refused first (NaN != 0 would read as DIN 1); DIN: any value other than 0; value input: the value
// within the port range.
bool input_value(PortRole role, double value, mqtt_model::Range range, double &out)
{
  if (!std::isfinite(value))
  {
    return false;
  }
  if (role == PortRole::BinaryIn)
  {
    out = value != 0.0 ? 1.0 : 0.0;
    return true;
  }
  if (value < range.min || value > range.max)
  {
    return false;
  }
  out = value;
  return true;
}

// One to one; None stays None.
ChannelError channel_error(modbus_rtu::TxError e)
{
  switch (e)
  {
  case modbus_rtu::TxError::None: return ChannelError::None;
  case modbus_rtu::TxError::Timeout: return ChannelError::Timeout;
  case modbus_rtu::TxError::Crc: return ChannelError::Crc;
  case modbus_rtu::TxError::Frame:
  case modbus_rtu::TxError::Length:
  case modbus_rtu::TxError::Function: return ChannelError::Frame;
  case modbus_rtu::TxError::Exception: return ChannelError::Exception;
  case modbus_rtu::TxError::Aborted: return ChannelError::Aborted;
  }
  return ChannelError::Frame;
}

// A full queue is the only refusal that passes by itself; the others mean the bus does not take requests.
ChannelError submit_error(modbus_rtu::SubmitResult r)
{
  switch (r)
  {
  case modbus_rtu::SubmitResult::Ok: return ChannelError::None;
  case modbus_rtu::SubmitResult::Full: return ChannelError::QueueFull;
  case modbus_rtu::SubmitResult::Invalid:
  case modbus_rtu::SubmitResult::NoBus: return ChannelError::BusOff;
  }
  return ChannelError::BusOff;
}

// Names of ChannelError, in its order.
const char *channel_error_name(ChannelError e)
{
  constexpr const char *kNames[] = {"none",    "timeout",    "crc",     "frame",       "exception",
                                    "aborted", "queue_full", "bus_off", "out_of_range"};
  const auto i = static_cast<std::size_t>(e);
  return i < sizeof kNames / sizeof kNames[0] ? kNames[i] : "frame";
}

// max(3 x period, 10 s); the period is at most one hour, so 3 x period fits 32 bits.
uint32_t no_data_ms(uint32_t period_ms)
{
  const uint32_t three = kNoDataPeriods * period_ms;
  return three > kNoDataMinMs ? three : kNoDataMinMs;
}

// Keeps the time of the value.
void input_received(InputState &s, uint32_t now_ms)
{
  s.has_value = true;
  s.last_ms = now_ms;
}

// Strictly more than the time: exactly no_data_ms is still data.
InputEvent input_tick(InputState &s, uint32_t now_ms, uint32_t period_ms, bool paused)
{
  if (paused || !s.has_value || now_ms - s.last_ms <= no_data_ms(period_ms))
  {
    return InputEvent::None;
  }
  s.has_value = false;
  return InputEvent::NoData;
}

// The pause does not count.
void input_resume(InputState &s, uint32_t now_ms)
{
  if (s.has_value)
  {
    s.last_ms = now_ms;
  }
}

// Bound input, running, no value.
bool counts_no_data(bool bound_input, bool paused, const InputState &s)
{
  return bound_input && !paused && !s.has_value;
}

// PowerUp at the first call without Lua, then LuaNotLoaded; LuaApply with Lua (plugins::output_action).
bool output_want(OutputState &s, bool lua_loaded, double port_value, double &want)
{
  plugins::OutputInput in;
  in.event = lua_loaded ? plugins::OutputEvent::LuaApply
                        : (s.started ? plugins::OutputEvent::LuaNotLoaded : plugins::OutputEvent::PowerUp);
  in.port_seen = true;
  in.port_value = port_value != 0.0 ? 1 : 0;
  const plugins::OutputAction act = plugins::output_action(in);
  s.started = true;
  if (!act.drive)
  {
    return false;
  }
  want = in.event == plugins::OutputEvent::LuaApply ? port_value : (act.level ? 1.0 : 0.0);
  return true;
}

// Never written, changed, or the period; a failure waits its retry time.
bool write_due(const OutputState &s, double want, uint32_t period_ms, uint32_t retry_ms, uint32_t now_ms, bool paused)
{
  if (paused || (s.failed && !elapsed(now_ms, s.fail_ms, retry_ms)))
  {
    return false;
  }
  if (!s.written || want != s.last)
  {
    return true;
  }
  return period_ms > 0 && elapsed(now_ms, s.last_ms, period_ms);
}

// Good write: the value and its time; the failure is over.
void write_done(OutputState &s, double value, uint32_t now_ms)
{
  s.written = true;
  s.last = value;
  s.last_ms = now_ms;
  s.failed = false;
}

// Failed write: retried after the retry time.
void write_failed(OutputState &s, uint32_t now_ms)
{
  s.failed = true;
  s.fail_ms = now_ms;
}

// Forget the last write, so the current value goes out once.
void output_resume(OutputState &s)
{
  s.written = false;
}

// Never read, or the period (at least the retry time after a failure) passed.
bool read_due(bool ever, uint32_t last_ms, uint32_t period_ms, uint32_t now_ms, bool failed, uint32_t retry_ms)
{
  const uint32_t wait = failed && retry_ms > period_ms ? retry_ms : period_ms;
  return !ever || elapsed(now_ms, last_ms, wait);
}

// One busy channel blocks the bus; writes in file order; reads in turn after `after`.
int pick_next(const Candidate *c, uint8_t n, uint8_t bus, uint8_t after)
{
  int write = -1;
  for (uint8_t i = 0; i < n; ++i)
  {
    if (c[i].bus != bus)
    {
      continue;
    }
    if (c[i].busy)
    {
      return -1;
    }
    if (write < 0 && c[i].write)
    {
      write = i;
    }
  }
  if (write >= 0)
  {
    return write;
  }
  for (uint8_t k = 1; k <= n; ++k)
  {
    const uint8_t i = static_cast<uint8_t>((after + k) % n);
    if (c[i].bus == bus && c[i].read)
    {
      return i;
    }
  }
  return -1;
}

// Bits per character from the frame format; the wire time is rounded up to whole milliseconds.
uint32_t tx_wire_ms(const modbus_rtu::SerialParams &s, std::size_t len)
{
  if (s.baud == 0)
  {
    return 0;
  }
  const uint64_t bits = 1u + 8u + (s.parity != modbus_rtu::Parity::None ? 1u : 0u) +
                        (s.stop != modbus_rtu::StopBits::One ? 2u : 1u);
  const uint64_t total_ms = (static_cast<uint64_t>(len) * bits * 1000u + s.baud - 1u) / s.baud;
  return static_cast<uint32_t>(total_ms);
}

// Wire time plus the caller's slack.
uint32_t tx_budget_ms(const modbus_rtu::SerialParams &s, std::size_t len, uint32_t slack_ms)
{
  return tx_wire_ms(s, len) + slack_ms;
}

// Strictly later than the budget, as the old response-timeout check.
bool tx_overdue(uint32_t elapsed_ms, uint32_t budget_ms)
{
  return elapsed_ms > budget_ms;
}

} // namespace modbus_model
