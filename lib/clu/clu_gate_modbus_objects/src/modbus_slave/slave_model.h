#pragma once

// Purpose: pure decisions of the GATE slave objects ModbusSlaveConfigRTU (class 202, object_modbus_config_v1.xml) and
// ModbusSlaveRTU (class 204, object_modbus_slave_rtu_v1.xml), docs/gate-modbus/modbus.md section 8, without Lua:
// the configuration with the OM ranges, the serial format of the slave port, the map entry of an object, and the
// conversion between Value / RawValue and the object's registers.  Points the sources leave open follow the choices
// written into Z-538.
// No state; any thread.

#include <cstddef>
#include <cstdint>

#include "modbus_codec.h"
#include "modbus_frame.h"
#include "modbus_slave.h"

namespace gate_objects::slave
{

// Feature indices of object_modbus_config_v1.xml (they start at 1 here, docs/gate-modbus/modbus.md 8.2).
inline constexpr int kPortSpeed = 1;
inline constexpr int kPortParity = 2;
inline constexpr int kPortStopBits = 3;

// Feature indices of object_modbus_slave_rtu_v1.xml (0, 1 and 5 do not exist).
inline constexpr int kDeviceAddress = 2;
inline constexpr int kRegisterAddress = 3;
inline constexpr int kRegisterType = 4;
inline constexpr int kDataType = 6;
inline constexpr int kDataWidth = 7;
inline constexpr int kEndianness = 8;
inline constexpr int kInitialValue = 9;
inline constexpr int kValue = 10;
inline constexpr int kRawValue = 11;
// Execute method SetValue and event OnValueChange of the XML.
inline constexpr int kSetValue = 0;
inline constexpr int kOnValueChange = 0;

// Longest InitialValue / SetValue text kept.
inline constexpr std::size_t kTextCap = 25;

// ModbusSlaveConfigRTU features with the XML defaults.
struct PortConfig
{
  std::uint32_t baud = 19200;
  std::uint8_t parity = 0;
  std::uint8_t stop_bits = 0;
};

// Stores port feature `index` when `value` is in its XML list (speeds 1200-115200, Parity / StopBits 0-2); false
// (unchanged) otherwise.
bool set_port(PortConfig &c, int index, double value);
// Value of port feature `index`; false for another index.
bool get_port(const PortConfig &c, int index, double &out);
// Serial format of the slave port.
modbus_rtu::SerialParams serial_params(const PortConfig &c);

// ModbusSlaveRTU configuration with the XML defaults (DeviceAddress and RegisterAddress have none: 0).
struct Config
{
  std::uint16_t register_address = 0;
  std::uint8_t device = 0;
  std::uint8_t register_type = 2;
  std::uint8_t data_type = 0;
  std::uint8_t data_width = 16;
  std::uint8_t endianness = 1;
  char initial_value[kTextCap] = "0";
};

// Stores numeric feature `index` when `value` is an integer of its XML range or list; false (unchanged) otherwise.
bool set_number(Config &c, int index, double value);
// Stores InitialValue; false for another index or a text longer than kTextCap - 1.
bool set_text(Config &c, int index, const char *text);
// Stored value of configuration feature `index`; false for InitialValue, Value and RawValue.
bool get_number(const Config &c, int index, double &out);

// True when the configuration is the one that sends the GATE into emergency mode: float with DataWidth 16 or 48
// (M:6304, docs/gate-modbus/modbus.md 6.1; applied to the slave objects too, Z-538).
bool needs_emergency(const Config &c);

// Map entry of `c` (unit, table, address, register count, registers zero); false for float 16/48.
bool entry_of(const Config &c, modbus_rtu::SlaveRegister &out);

// Value and RawValue of an object.  The slave object has no Divisor, so RawValue ("value before scaling") equals
// Value, read the same way as the ModbusRTU RawValue (after the data type, without a divisor), Z-538.
struct Values
{
  double value = 0;
  double raw = 0;
};

// Registers of `value` for `c`: bits take 0 or 1 only, registers through the codec (rounded to an integer, float
// not rounded); false (registers unchanged) for a value outside the type and width or an unusable format.
bool encode(const Config &c, double value, std::uint16_t *regs, Values &out);

// Values of registers `regs` of `c`; false for an unusable format.
bool decode(const Config &c, const std::uint16_t *regs, Values &out);

// Number of a SetValue / InitialValue text ("12", "-3.5"); false for an empty or non-numeric text.
bool parse_value(const char *text, double &out);

} // namespace gate_objects::slave
