#pragma once

// Value codec of a Modbus register value (OM ModbusRTU object, object_modbus_rtu_v1.xml in
// docs/non-free/clu-firmware/api/clu-api-full.csv): register type, data type, data width 16/32/48/64 bits
// (1-4 registers),
// endianness, bit field and the decimal divisor.  The enum values are the OM feature indices.  Pure logic, any
// thread (no state).
//
// Decode: registers -> raw word (endianness) -> bit field -> type (unsigned / signed / float) -> divided by the
// divisor.  Encode is the inverse; a bit field is merged into the current raw word (the other bits unchanged).
// How the CLU itself applies these features is analysed in later stages; this codec follows the feature
// descriptions only.  Float is defined for the 32 and 64 bit widths (IEEE 754 single / double) and without a bit
// field; the other combinations are refused (format_valid() false).

#include <cstddef>
#include <cstdint>

namespace modbus_rtu
{

// OM RegisterType: 0 coils, 1 discrete inputs, 2 holding registers, 3 input registers.
enum class RegisterType : uint8_t
{
  Coils = 0,
  DiscreteInputs = 1,
  HoldingRegisters = 2,
  InputRegisters = 3,
};

// OM DataType: 0 unsigned, 1 signed, 2 float.
enum class DataType : uint8_t
{
  Unsigned = 0,
  Signed = 1,
  Float = 2,
};

// OM Endianness: word order / byte order inside a register.  1 is the OM default.
enum class Endianness : uint8_t
{
  WordsBeBytesBe = 0,
  WordsLeBytesBe = 1,
  WordsBeBytesLe = 2,
  WordsLeBytesLe = 3,
};

// Decimal divisor as an exact fraction: value = raw * 10^scale / num (num != 0).  "0.1" = 1 / 10^1 -> num 1, scale 1.
struct Divisor
{
  int64_t num = 1;
  uint8_t scale = 0;
};

// Longest divisor text and its most fractional digits.
constexpr std::size_t kDivisorTextMax = 24;
constexpr uint8_t kDivisorMaxScale = 9;

// Parses a decimal divisor ("1", "10", "0.1", "-2.5"): optional '-', digits, at most one '.', at most 18 digits and
// kDivisorMaxScale decimals, not zero.  false (out unchanged) otherwise.
bool parse_divisor(const char *text, Divisor &out);

struct ValueFormat
{
  DataType type = DataType::Unsigned;
  uint8_t width_bits = 16;                     // OM DataWidth: 16, 32, 48, 64
  Endianness endian = Endianness::WordsLeBytesBe; // OM default 1
  uint8_t field_width = 0;                     // OM BitFieldWidth 0-64 (0 = whole word)
  uint8_t field_pos = 0;                       // OM BitFieldPosition 0-63
  Divisor divisor;
};

// Registers of the width (1-4); 0 for an invalid width.
uint8_t register_count(uint8_t width_bits);

// True for a format this codec handles (width 16/32/48/64, field inside the width, float only 32/64 without a field,
// endianness 0-3, type 0-2).
bool format_valid(const ValueFormat &f);

// Raw word of `regs` (register_count() registers, as read) in the format's endianness; most significant first after
// the reorder.
uint64_t registers_to_raw(const uint16_t *regs, const ValueFormat &f);
// Registers of raw word `raw` in the format's endianness (inverse of registers_to_raw).
void raw_to_registers(uint64_t raw, const ValueFormat &f, uint16_t *regs);

// Decodes `regs` into `out`; false for an invalid format.
bool decode(const uint16_t *regs, const ValueFormat &f, double &out);

// Encodes `value` into `regs`: the value times the divisor rounded to the nearest integer (float: not rounded),
// merged into `current` (the raw word read before) when a bit field is set.  false for an invalid format or a value
// outside the field / width range (regs unchanged).
bool encode(double value, const ValueFormat &f, uint64_t current, uint16_t *regs);

} // namespace modbus_rtu
