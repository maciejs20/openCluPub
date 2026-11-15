// Purpose: pure decisions of the GATE slave objects (slave_model.h): ranges, serial format, map entry and the value
// conversion.

#include "modbus_slave/slave_model.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace gate_objects::slave
{
namespace
{

// TransmissionSpeed list of the XML.
constexpr std::uint32_t kSpeeds[] = {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200};
// Highest Parity / StopBits / DataType, RegisterType / Endianness, DeviceAddress and RegisterAddress of the XML.
constexpr double kMax2 = 2;
constexpr double kMax3 = 3;
constexpr double kMaxDevice = 255;
constexpr double kMaxRegister = 65535;
// DataType float.
constexpr std::uint8_t kFloat = 2;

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

// True for coils and discrete inputs.
bool bit_item(const Config &c)
{
  return c.register_type == static_cast<std::uint8_t>(modbus_rtu::RegisterType::Coils) ||
         c.register_type == static_cast<std::uint8_t>(modbus_rtu::RegisterType::DiscreteInputs);
}

// Codec format of `c` (no bit field, divisor 1); false when the codec refuses it (float 16/48).
bool format_of(const Config &c, modbus_rtu::ValueFormat &out)
{
  out = modbus_rtu::ValueFormat{};
  out.type = static_cast<modbus_rtu::DataType>(c.data_type);
  out.width_bits = c.data_width;
  out.endian = static_cast<modbus_rtu::Endianness>(c.endianness);
  return modbus_rtu::format_valid(out);
}

} // namespace

// Speed from the list, parity and stop bits 0-2.
bool set_port(PortConfig &c, int index, double value)
{
  if (index == kPortSpeed && speed_listed(value))
  {
    c.baud = static_cast<std::uint32_t>(value);
    return true;
  }
  if ((index == kPortParity || index == kPortStopBits) && whole_in(value, 0, kMax2))
  {
    (index == kPortParity ? c.parity : c.stop_bits) = static_cast<std::uint8_t>(value);
    return true;
  }
  return false;
}

// Stored values.
bool get_port(const PortConfig &c, int index, double &out)
{
  switch (index)
  {
  case kPortSpeed: out = c.baud; return true;
  case kPortParity: out = c.parity; return true;
  case kPortStopBits: out = c.stop_bits; return true;
  default: return false;
  }
}

// OM indices equal the codec enums.
modbus_rtu::SerialParams serial_params(const PortConfig &c)
{
  modbus_rtu::SerialParams s;
  s.baud = c.baud;
  s.parity = static_cast<modbus_rtu::Parity>(c.parity);
  s.stop = static_cast<modbus_rtu::StopBits>(c.stop_bits);
  return s;
}

// XML ranges and lists.
bool set_number(Config &c, int index, double value)
{
  switch (index)
  {
  case kDeviceAddress:
    if (!whole_in(value, 0, kMaxDevice))
    {
      return false;
    }
    c.device = static_cast<std::uint8_t>(value);
    return true;
  case kRegisterAddress:
    if (!whole_in(value, 0, kMaxRegister))
    {
      return false;
    }
    c.register_address = static_cast<std::uint16_t>(value);
    return true;
  case kRegisterType:
  case kEndianness:
    if (!whole_in(value, 0, kMax3))
    {
      return false;
    }
    (index == kRegisterType ? c.register_type : c.endianness) = static_cast<std::uint8_t>(value);
    return true;
  case kDataType:
    if (!whole_in(value, 0, kMax2))
    {
      return false;
    }
    c.data_type = static_cast<std::uint8_t>(value);
    return true;
  case kDataWidth:
    if (value != 16 && value != 32 && value != 48 && value != 64)
    {
      return false;
    }
    c.data_width = static_cast<std::uint8_t>(value);
    return true;
  default:
    return false;
  }
}

// InitialValue only; the text must fit.
bool set_text(Config &c, int index, const char *text)
{
  if (index != kInitialValue || text == nullptr || std::strlen(text) >= kTextCap)
  {
    return false;
  }
  std::snprintf(c.initial_value, kTextCap, "%s", text);
  return true;
}

// Stored configuration values.
bool get_number(const Config &c, int index, double &out)
{
  switch (index)
  {
  case kDeviceAddress: out = c.device; return true;
  case kRegisterAddress: out = c.register_address; return true;
  case kRegisterType: out = c.register_type; return true;
  case kDataType: out = c.data_type; return true;
  case kDataWidth: out = c.data_width; return true;
  case kEndianness: out = c.endianness; return true;
  default: return false;
  }
}

// Float with a width of 16 or 48 bits.
bool needs_emergency(const Config &c)
{
  return c.data_type == kFloat && (c.data_width == 16 || c.data_width == 48);
}

// Bits are one item; registers follow DataWidth.
bool entry_of(const Config &c, modbus_rtu::SlaveRegister &out)
{
  out = modbus_rtu::SlaveRegister{};
  out.unit = c.device;
  out.type = static_cast<modbus_rtu::RegisterType>(c.register_type);
  out.address = c.register_address;
  if (bit_item(c))
  {
    out.count = 1;
    return true;
  }
  modbus_rtu::ValueFormat f;
  if (!format_of(c, f))
  {
    return false;
  }
  out.count = modbus_rtu::register_count(f.width_bits);
  return true;
}

// Bits 0 / 1; registers by the codec, then decoded back so Value shows what the registers hold.
bool encode(const Config &c, double value, std::uint16_t *regs, Values &out)
{
  if (bit_item(c))
  {
    if (value != 0 && value != 1)
    {
      return false;
    }
    regs[0] = static_cast<std::uint16_t>(value);
    out.value = value;
    out.raw = value;
    return true;
  }
  modbus_rtu::ValueFormat f;
  std::uint16_t tmp[4] = {};
  if (std::isnan(value) || !format_of(c, f) || !modbus_rtu::encode(value, f, 0, tmp))
  {
    return false;
  }
  for (int i = 0; i < 4; ++i)
  {
    regs[i] = tmp[i];
  }
  return decode(c, regs, out);
}

// Bits from bit 0 of the first register; registers by the codec.
bool decode(const Config &c, const std::uint16_t *regs, Values &out)
{
  if (bit_item(c))
  {
    out.value = (regs[0] & 1u) != 0 ? 1 : 0;
    out.raw = out.value;
    return true;
  }
  modbus_rtu::ValueFormat f;
  if (!format_of(c, f) || !modbus_rtu::decode(regs, f, out.value))
  {
    return false;
  }
  out.raw = out.value;
  return true;
}

// Whole text must be a number.
bool parse_value(const char *text, double &out)
{
  if (text == nullptr || *text == '\0')
  {
    return false;
  }
  char *end = nullptr;
  out = std::strtod(text, &end);
  return end != text && *end == '\0' && !std::isnan(out);
}

} // namespace gate_objects::slave
