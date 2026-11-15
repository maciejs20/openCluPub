// Purpose: pure decisions of the GATE ModbusRTU object (rtu_model.h): ranges, readback, requests, decode, error
// codes, scheduling and events.

#include "modbus_rtu/rtu_model.h"

#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gate_objects::rtu
{
namespace
{

// TransmissionSpeed list of the XML.
constexpr std::uint32_t kSpeeds[] = {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200};
// Largest ResponseTimeout and RefreshInterval of the XML, ms.
constexpr double kTimeoutMin = 25;
constexpr double kTimeoutMax = 6400;
constexpr double kRefreshMax = 300000;
// Largest InputOutputCount, DataWidth bits of a register.
constexpr double kIoCountMax = 64;
constexpr std::uint8_t kRegisterBits = 16;

// True when `v` is a whole number within [lo, hi].
bool whole_in(double v, double lo, double hi)
{
  return v >= lo && v <= hi && std::floor(v) == v;
}

// True for a speed of the XML list.
bool speed_listed(double v)
{
  for (const std::uint32_t s : kSpeeds)
  {
    if (v == static_cast<double>(s))
    {
      return true;
    }
  }
  return false;
}

// True for DataWidth 16, 32, 48 or 64.
bool width_listed(double v)
{
  return v == 16 || v == 32 || v == 48 || v == 64;
}

// Highest accepted value of an 8-bit enum-like feature, -1 for indices that are not one.
double enum_max(int index)
{
  switch (index)
  {
  case kParity:
  case kStopBits:
  case kDataType:
    return 2;
  case kRegisterType:
  case kEndianness:
    return 3;
  case kAlwaysWriteMultiple:
  case kInitialValueAccess:
    return 1;
  case kDeviceAddress:
    return 255;
  case kBitFieldWidth:
    return 64;
  case kBitFieldPosition:
    return 63;
  default:
    return -1;
  }
}

// Field of `c` holding the 8-bit feature `index`; nullptr for other indices.
std::uint8_t *byte_field(Config &c, int index)
{
  switch (index)
  {
  case kParity: return &c.parity;
  case kStopBits: return &c.stop_bits;
  case kDeviceAddress: return &c.device;
  case kRegisterType: return &c.register_type;
  case kAlwaysWriteMultiple: return &c.always_multiple;
  case kDataType: return &c.data_type;
  case kEndianness: return &c.endianness;
  case kBitFieldWidth: return &c.field_width;
  case kBitFieldPosition: return &c.field_position;
  case kInitialValueAccess: return &c.initial_access;
  default: return nullptr;
  }
}

// Stores the features of wider types (speed, timeout, refresh, register, count, width); false when not one of
// them or out of range.
bool set_wide(Config &c, int index, double v)
{
  switch (index)
  {
  case kSpeed:
    if (!speed_listed(v))
    {
      return false;
    }
    c.baud = static_cast<std::uint32_t>(v);
    return true;
  case kResponseTimeout:
    if (!whole_in(v, kTimeoutMin, kTimeoutMax))
    {
      return false;
    }
    c.timeout_ms = static_cast<std::uint16_t>(v);
    return true;
  case kRefreshInterval:
    if (!whole_in(v, 0, kRefreshMax))
    {
      return false;
    }
    c.refresh_ms = static_cast<std::uint32_t>(v);
    return true;
  case kRegisterAddress:
    if (!whole_in(v, 0, UINT16_MAX))
    {
      return false;
    }
    c.register_address = static_cast<std::uint16_t>(v);
    return true;
  case kInputOutputCount:
    if (!whole_in(v, 1, kIoCountMax))
    {
      return false;
    }
    c.io_count = static_cast<std::uint8_t>(v);
    return true;
  case kDataWidth:
    if (!width_listed(v))
    {
      return false;
    }
    c.data_width = static_cast<std::uint8_t>(v);
    return true;
  default:
    return false;
  }
}

// True for coils and discrete inputs (bit items).
bool bit_items(const Config &c)
{
  return c.register_type <= static_cast<std::uint8_t>(modbus_rtu::RegisterType::DiscreteInputs);
}

// True for DataType float.
bool is_float(const Config &c)
{
  return c.data_type == static_cast<std::uint8_t>(modbus_rtu::DataType::Float);
}

// Stored value of a configuration feature, without the readback rules; false for other indices.
bool stored_number(const Config &c, int index, double &out)
{
  switch (index)
  {
  case kSpeed: out = c.baud; return true;
  case kParity: out = c.parity; return true;
  case kStopBits: out = c.stop_bits; return true;
  case kDeviceAddress: out = c.device; return true;
  case kResponseTimeout: out = c.timeout_ms; return true;
  case kRefreshInterval: out = c.refresh_ms; return true;
  case kRegisterAddress: out = c.register_address; return true;
  case kRegisterType: out = c.register_type; return true;
  case kAlwaysWriteMultiple: out = c.always_multiple; return true;
  case kInputOutputCount: out = c.io_count; return true;
  case kDataType: out = c.data_type; return true;
  case kDataWidth: out = c.data_width; return true;
  case kEndianness: out = c.endianness; return true;
  case kBitFieldWidth: out = c.field_width; return true;
  case kBitFieldPosition: out = c.field_position; return true;
  case kInitialValueAccess: out = c.initial_access; return true;
  default: return false;
  }
}

// Bit mask of the `n` low bits (n 1-64).
std::uint64_t low_bits(std::uint8_t n)
{
  return n >= 64 ? ~0ull : (1ull << n) - 1u;
}

// Coil write of bit mask `value` (whole, 0 … 2^n - 1); false outside.
bool build_coil_write(const Config &c, double value, modbus_rtu::Request &out, Decoded &after)
{
  const double top = std::ldexp(1.0, c.io_count);
  if (!(value >= 0 && value < top && std::floor(value) == value))
  {
    return false;
  }
  const auto mask = static_cast<std::uint64_t>(value);
  const bool single = c.io_count == 1 && c.always_multiple == 0;
  out.fc = single ? modbus_rtu::Function::WriteSingleCoil : modbus_rtu::Function::WriteMultipleCoils;
  out.count = c.io_count;
  for (std::uint16_t i = 0; i < c.io_count; ++i)
  {
    modbus_rtu::set_coil(out, i, ((mask >> i) & 1u) != 0);
  }
  after.value = value;
  after.raw = value;
  after.raw_word = mask;
  return true;
}

// Holding register write of `value` merged into `current_raw`; false for an unusable format or a value outside it.
bool build_register_write(const Config &c, double value, std::uint64_t current_raw, modbus_rtu::Request &out,
                          Decoded &after)
{
  modbus_rtu::ValueFormat f;
  if (!value_format(c, f))
  {
    return false;
  }
  std::uint16_t regs[4] = {};
  if (!modbus_rtu::encode(value, f, current_raw, regs))
  {
    return false;
  }
  const std::uint8_t n = modbus_rtu::register_count(f.width_bits);
  const bool single = n == 1 && c.always_multiple == 0;
  out.fc = single ? modbus_rtu::Function::WriteSingleRegister : modbus_rtu::Function::WriteMultipleRegisters;
  out.count = n;
  for (std::uint16_t i = 0; i < n; ++i)
  {
    modbus_rtu::set_register(out, i, regs[i]);
  }
  // The held Value is what a read of the written registers gives (rounding of the divisor applied).
  modbus_rtu::ValueFormat unscaled = f;
  unscaled.divisor = {};
  after.raw_word = modbus_rtu::registers_to_raw(regs, f) & low_bits(static_cast<std::uint8_t>(n * kRegisterBits));
  return modbus_rtu::decode(regs, unscaled, after.raw) && modbus_rtu::decode(regs, f, after.value);
}

} // namespace

// Wide features by their type, the 8-bit ones by their enum range; whole numbers only.
bool set_number(Config &c, int index, double value)
{
  if (set_wide(c, index, value))
  {
    return true;
  }
  std::uint8_t *field = byte_field(c, index);
  const double max = enum_max(index);
  if (field == nullptr || !whole_in(value, 0, max))
  {
    return false;
  }
  *field = static_cast<std::uint8_t>(value);
  return true;
}

// Divisor and InitialValue only; the text must fit.
bool set_text(Config &c, int index, const char *text)
{
  if (text == nullptr || std::strlen(text) >= kTextCap)
  {
    return false;
  }
  char *dst = index == kDivisor ? c.divisor : (index == kInitialValue ? c.initial_value : nullptr);
  if (dst == nullptr)
  {
    return false;
  }
  std::snprintf(dst, kTextCap, "%s", text);
  return true;
}

// Stored value with the manual's readback rules.
bool get_number(const Config &c, int index, double &out)
{
  if (!stored_number(c, index, out))
  {
    return false;
  }
  const bool format_feature = index >= kDataType && index <= kBitFieldPosition;
  if (format_feature && bit_items(c))
  {
    out = 0;
  }
  else if ((index == kBitFieldWidth || index == kBitFieldPosition) && is_float(c))
  {
    out = 0;
  }
  else if (index == kBitFieldWidth && c.field_width == 0)
  {
    out = c.data_width;
  }
  return true;
}

// Coils, discrete inputs and float read Divisor as 0.
bool divisor_reads_zero(const Config &c)
{
  return bit_items(c) || is_float(c);
}

// Effective codec format; see the header for the corrections.
bool value_format(const Config &c, modbus_rtu::ValueFormat &out)
{
  modbus_rtu::ValueFormat f;
  f.type = static_cast<modbus_rtu::DataType>(c.data_type);
  f.width_bits = c.data_width;
  f.endian = static_cast<modbus_rtu::Endianness>(c.endianness);
  if (!is_float(c))
  {
    if (c.field_width != 0)
    {
      if (c.field_position >= c.data_width)
      {
        return false;
      }
      const std::uint8_t room = static_cast<std::uint8_t>(c.data_width - c.field_position);
      f.field_width = c.field_width < room ? c.field_width : room;
      f.field_pos = c.field_position;
    }
    if (!modbus_rtu::parse_divisor(c.divisor, f.divisor))
    {
      return false;
    }
  }
  if (!modbus_rtu::format_valid(f))
  {
    return false;
  }
  out = f;
  return true;
}

// Float with a width of 16 or 48 bits.
bool needs_emergency(const Config &c)
{
  return is_float(c) && (c.data_width == 16 || c.data_width == 48);
}

// Baud, parity and stop bits of the object.
modbus_rtu::SerialParams serial_params(const Config &c)
{
  modbus_rtu::SerialParams s;
  s.baud = c.baud;
  s.parity = static_cast<modbus_rtu::Parity>(c.parity);
  s.stop = static_cast<modbus_rtu::StopBits>(c.stop_bits);
  return s;
}

// FC by register type; the count from InputOutputCount or DataWidth.
bool build_read(const Config &c, modbus_rtu::Request &out)
{
  out = {};
  out.unit = c.device;
  out.address = c.register_address;
  if (bit_items(c))
  {
    out.fc = c.register_type == 0 ? modbus_rtu::Function::ReadCoils : modbus_rtu::Function::ReadDiscreteInputs;
    out.count = c.io_count;
  }
  else
  {
    modbus_rtu::ValueFormat f;
    if (!value_format(c, f))
    {
      return false;
    }
    out.fc = c.register_type == static_cast<std::uint8_t>(modbus_rtu::RegisterType::HoldingRegisters)
                 ? modbus_rtu::Function::ReadHoldingRegisters
                 : modbus_rtu::Function::ReadInputRegisters;
    out.count = modbus_rtu::register_count(f.width_bits);
  }
  return modbus_rtu::request_valid(out);
}

// Coils and holding registers only.
bool build_write(const Config &c, double value, std::uint64_t current_raw, modbus_rtu::Request &out, Decoded &after)
{
  out = {};
  out.unit = c.device;
  out.address = c.register_address;
  bool built = false;
  if (c.register_type == static_cast<std::uint8_t>(modbus_rtu::RegisterType::Coils))
  {
    built = build_coil_write(c, value, out, after);
  }
  else if (c.register_type == static_cast<std::uint8_t>(modbus_rtu::RegisterType::HoldingRegisters))
  {
    built = build_register_write(c, value, current_raw, out, after);
  }
  return built && modbus_rtu::request_valid(out);
}

// Bit mask for bit items, codec values for registers.
bool decode_read(const Config &c, const modbus_rtu::Response &r, Decoded &out)
{
  if (bit_items(c))
  {
    std::uint64_t mask = 0;
    for (std::uint16_t i = 0; i < c.io_count; ++i)
    {
      mask |= modbus_rtu::response_bit(r, i) ? (1ull << i) : 0u;
    }
    out.raw_word = mask;
    out.raw = static_cast<double>(mask);
    out.value = out.raw;
    return true;
  }
  modbus_rtu::ValueFormat f;
  if (!value_format(c, f))
  {
    return false;
  }
  std::uint16_t regs[4] = {};
  const std::uint8_t n = modbus_rtu::register_count(f.width_bits);
  for (std::uint16_t i = 0; i < n; ++i)
  {
    regs[i] = modbus_rtu::response_register(r, i);
  }
  modbus_rtu::ValueFormat unscaled = f;
  unscaled.divisor = {};
  out.raw_word = modbus_rtu::registers_to_raw(regs, f) & low_bits(static_cast<std::uint8_t>(n * kRegisterBits));
  return modbus_rtu::decode(regs, unscaled, out.raw) && modbus_rtu::decode(regs, f, out.value);
}

// Code per transport outcome.
std::int16_t error_code(modbus_rtu::TxError e, std::uint8_t raw_exception)
{
  switch (e)
  {
  case modbus_rtu::TxError::None:
    return kErrNone;
  case modbus_rtu::TxError::Timeout:
    return kErrTimeout;
  case modbus_rtu::TxError::Crc:
  case modbus_rtu::TxError::Frame:
    return kErrFrame;
  case modbus_rtu::TxError::Length:
    return kErrLength;
  case modbus_rtu::TxError::Function:
    return kErrFunction;
  case modbus_rtu::TxError::Exception:
    return static_cast<std::int16_t>(raw_exception);
  case modbus_rtu::TxError::Aborted:
  default:
    return kErrConnection;
  }
}

// Initial transfer, write, read, poll.
Action next_action(const Config &c, const Pending &p, std::uint32_t now_ms)
{
  if (p.initial)
  {
    return c.initial_access == 0 ? Action::InitialRead : Action::InitialWrite;
  }
  if (p.write)
  {
    return Action::Write;
  }
  if (p.read)
  {
    return Action::Read;
  }
  if (c.refresh_ms > 0 && (!p.polled || now_ms - p.last_poll_ms >= c.refresh_ms))
  {
    return Action::Poll;
  }
  return Action::None;
}

// 0 for pending work, the rest of the refresh period, or UINT32_MAX.
std::uint32_t due_left_ms(const Config &c, const Pending &p, std::uint32_t now_ms)
{
  if (next_action(c, p, now_ms) != Action::None)
  {
    return 0;
  }
  if (c.refresh_ms == 0)
  {
    return UINT32_MAX;
  }
  return c.refresh_ms - (now_ms - p.last_poll_ms);
}

// Event set per action and outcome.
Events finish_events(Action a, bool ok, bool value_changed)
{
  Events e;
  e.error = !ok;
  e.change = ok && value_changed;
  e.read = a == Action::Read;
  e.written = a == Action::Write;
  return e;
}

// No OnValueRead handler.
bool read_waits(bool has_on_value_read)
{
  return !has_on_value_read;
}

// No OnValueChange and no OnValueRead handler.
bool write_waits(bool has_on_value_change, bool has_on_value_read)
{
  return !has_on_value_change && !has_on_value_read;
}

} // namespace gate_objects::rtu
