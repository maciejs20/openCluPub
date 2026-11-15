#pragma once

// Purpose: pure decisions of the GATE ModbusRTU object (class 203, object_modbus_rtu_v1.xml,
// docs/gate-modbus/modbus.md sections 4-7) without Lua: the configuration with the OM ranges, what a getter reads,
// the request of a read or a write, the decode of an answer into Value / RawValue, the ErrorCode of a failed
// transaction, the choice of the next transaction of one object and the events of a finished one.  Points the
// sources leave open follow the backlog entries named at each function (Z-531 … Z-537, Z-551).
// No state; any thread.

#include <cstddef>
#include <cstdint>

#include "modbus_bus.h"
#include "modbus_codec.h"
#include "modbus_frame.h"

namespace gate_objects::rtu
{

// Feature indices of object_modbus_rtu_v1.xml (3, 4, 9 and 13 do not exist).
inline constexpr int kSpeed = 0;
inline constexpr int kParity = 1;
inline constexpr int kStopBits = 2;
inline constexpr int kDeviceAddress = 5;
inline constexpr int kResponseTimeout = 6;
inline constexpr int kRefreshInterval = 7;
inline constexpr int kRegisterAddress = 8;
inline constexpr int kRegisterType = 10;
inline constexpr int kAlwaysWriteMultiple = 11;
inline constexpr int kInputOutputCount = 12;
inline constexpr int kDataType = 14;
inline constexpr int kDataWidth = 15;
inline constexpr int kEndianness = 16;
inline constexpr int kBitFieldWidth = 17;
inline constexpr int kBitFieldPosition = 18;
inline constexpr int kDivisor = 19;
inline constexpr int kInitialValueAccess = 20;
inline constexpr int kInitialValue = 21;
inline constexpr int kValue = 22;
inline constexpr int kRawValue = 23;
inline constexpr int kIsValueValid = 24;
inline constexpr int kErrorCode = 25;

// Execute methods and event addresses of the XML.
inline constexpr int kReadValue = 0;
inline constexpr int kWriteValue = 1;
inline constexpr int kOnValueChange = 0;
inline constexpr int kOnValueRead = 1;
inline constexpr int kOnValueWritten = 2;
inline constexpr int kOnError = 3;

// ErrorCode values of the XML (docs/gate-modbus/modbus.md 7.1).  -7 is listed for RTU by the manual only.
inline constexpr std::int16_t kErrNone = 0;
inline constexpr std::int16_t kErrTimeout = -2;
inline constexpr std::int16_t kErrFrame = -3;
inline constexpr std::int16_t kErrLength = -4;
inline constexpr std::int16_t kErrFunction = -5;
inline constexpr std::int16_t kErrInvalidState = -6;
inline constexpr std::int16_t kErrConnection = -7;

// Longest text of Divisor and InitialValue the object keeps (the codec's divisor limit).
inline constexpr std::size_t kTextCap = modbus_rtu::kDivisorTextMax + 1;

// Configuration features with the XML defaults (csv object_modbus_rtu_v1.xml; DeviceAddress has none: 0).
struct Config
{
  std::uint32_t baud = 19200;
  std::uint32_t refresh_ms = 1000;
  std::uint16_t timeout_ms = 300;
  std::uint16_t register_address = 0;
  std::uint8_t parity = 0;
  std::uint8_t stop_bits = 0;
  std::uint8_t device = 0;
  std::uint8_t register_type = 2;
  std::uint8_t always_multiple = 0;
  std::uint8_t io_count = 1;
  std::uint8_t data_type = 0;
  std::uint8_t data_width = 16;
  std::uint8_t endianness = 1;
  std::uint8_t field_width = 0;
  std::uint8_t field_position = 0;
  std::uint8_t initial_access = 0;
  char divisor[kTextCap] = "1";
  char initial_value[kTextCap] = "0";
};

// Stores numeric feature `index` when `value` is an integer of its XML range or list; false (config unchanged)
// otherwise or for a non-numeric index.  What the GATE does with other values is not stated (Z-531, Z-550): the
// panel keeps the old value, like the GATE CLU object setters.
bool set_number(Config &c, int index, double value);

// Stores Divisor or InitialValue; false (unchanged) for another index or a text longer than kTextCap - 1.  The text
// is checked only when it is used (Z-536).
bool set_text(Config &c, int index, const char *text);

// Value a getter of configuration feature `index` reads: the stored value, except that DataType … Divisor read 0
// for coils and discrete inputs (M:6459-6461), the bit field reads 0 for float (M:6281-6283) and BitFieldWidth 0
// reads the whole DataWidth (M:6120).  False for Divisor, InitialValue and the state features.
bool get_number(const Config &c, int index, double &out);

// True when Divisor reads "0" instead of its text (coils, discrete inputs, float).
bool divisor_reads_zero(const Config &c);

// Codec format of `c`: float drops the bit field and the divisor; BitFieldWidth 0 takes the whole width with
// position 0; a field reaching past DataWidth is cut to DataWidth - position (M:6129).  False for a format the
// object cannot use: position at or past the width, an unparsable divisor, float 16/48 (M:6304: after the load the
// firmware starts emergency mode for it, see needs_emergency; -6 here covers a value set later from Lua).
bool value_format(const Config &c, modbus_rtu::ValueFormat &out);

// True when the configuration sends the GATE into emergency mode: DataType float with DataWidth 16 or 48 (M:6304).
// Checked once after the project load.
bool needs_emergency(const Config &c);

// Serial format of the object's transactions (per object, A-66).
modbus_rtu::SerialParams serial_params(const Config &c);

// Read request of `c`: FC 1 / 2 with InputOutputCount items, FC 3 / 4 with the registers of DataWidth.  False when
// the request is not valid (format, unit outside 1-247).
bool build_read(const Config &c, modbus_rtu::Request &out);

// Value, RawValue and raw word decoded from a read answer.
struct Decoded
{
  double value = 0;
  double raw = 0;
  std::uint64_t raw_word = 0;
};

// Write request of `value`: coils FC 5 for one item, else FC 15 (FC 15 always with AlwaysWriteMultiple; the value is
// a bit mask, first coil in bit 0, Z-536); holding registers FC 6 for one register, else FC 16 (FC 16 always with
// AlwaysWriteMultiple); a bit field is merged into `current_raw`, the last raw word known (Z-536).  `after` is what
// the object holds after success (Value, RawValue, raw word).  False for a read-only type, an invalid format or a
// value outside the range (Z-534: ErrorCode -6).
bool build_write(const Config &c, double value, std::uint64_t current_raw, modbus_rtu::Request &out, Decoded &after);

// Decodes the answer `r` to the read of `c`: coils / discrete inputs as a bit mask (first item bit 0, Z-536),
// registers through the codec; RawValue is the value after bit field and sign, before the divisor (Z-536,
// hypothesis).  False when the format is not usable.
bool decode_read(const Config &c, const modbus_rtu::Response &r, Decoded &out);

// ErrorCode of a finished transaction: 0, the slave's exception code, -2 timeout, -3 a reply that cannot be decoded
// (CRC, wrong unit or echo; CRC as -3 is a hypothesis, Z-534), -4 wrong length, -5 wrong function code (XML), -7 a
// transaction the bus aborted (reconfigured or switched off, Z-551).
std::int16_t error_code(modbus_rtu::TxError e, std::uint8_t raw_exception);

// What one object does next.
enum class Action : std::uint8_t
{
  None = 0,
  InitialRead,  // InitialValueAccess 0: first Value from the device
  InitialWrite, // InitialValueAccess 1: InitialValue to the device
  Write,        // WriteValue
  Read,         // ReadValue
  Poll,         // RefreshInterval elapsed
};

// Pending work of one object.
struct Pending
{
  bool initial = true;
  bool write = false;
  bool read = false;
  bool polled = false;          // a poll was started at least once
  std::uint32_t last_poll_ms = 0;
};

// Next action of an object: the initial transfer first (also with RefreshInterval 0, Z-537), then WriteValue,
// ReadValue, then a poll when RefreshInterval (> 0) has passed since the last start (Z-532: order and priority are
// not stated).
Action next_action(const Config &c, const Pending &p, std::uint32_t now_ms);

// Milliseconds until the next action of an object at `now_ms`: 0 when one is due, UINT32_MAX without any.
std::uint32_t due_left_ms(const Config &c, const Pending &p, std::uint32_t now_ms);

// Events of a finished transaction, in raising order: OnError before, OnValueChange before OnValueRead /
// OnValueWritten.  OnValueRead follows only ReadValue and OnValueWritten only WriteValue, on success and failure
// ("finished", Z-535); OnError on every failure (Z-534); OnValueChange when a successful transfer changed Value or
// gave the first valid one (Z-535).
struct Events
{
  bool error = false;
  bool change = false;
  bool read = false;
  bool written = false;
};
Events finish_events(Action a, bool ok, bool value_changed);

// True when ReadValue waits for its read: no OnValueRead handler (RTU:ReadValue/exec0, M:6747-6749).
bool read_waits(bool has_on_value_read);
// True when WriteValue waits for its write: neither OnValueChange nor OnValueRead has a handler (M:6045-6046,
// hypothesis of docs/gate-modbus/modbus.md 5.3, Z-535).
bool write_waits(bool has_on_value_change, bool has_on_value_read);

} // namespace gate_objects::rtu
