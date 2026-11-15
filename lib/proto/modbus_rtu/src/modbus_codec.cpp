// Value codec of a Modbus register value (see modbus_codec.h): divisor parse, register order, bit field, type and
// divisor in both directions.

#include "modbus_codec.h"

#include <cmath>
#include <cstring>

namespace modbus_rtu
{
namespace
{

constexpr uint8_t kRegisterBits = 16;
// Most digits of a divisor (fits int64 without overflow).
constexpr uint8_t kDivisorMaxDigits = 18;
// 2^63 and 2^64 as doubles: the encode range limits of the 64-bit widths.
constexpr double kTwo63 = 9223372036854775808.0;
constexpr double kTwo64 = 18446744073709551616.0;

// 10^n for n <= kDivisorMaxScale.
int64_t pow10(uint8_t n)
{
  int64_t p = 1;
  for (uint8_t i = 0; i < n; ++i)
  {
    p *= 10;
  }
  return p;
}

// Low `bits` bits set (bits 1-64).
uint64_t mask_of(uint8_t bits)
{
  return bits >= 64 ? ~0ull : (1ull << bits) - 1u;
}

// Swaps the bytes of a register.
uint16_t swap16(uint16_t v)
{
  return static_cast<uint16_t>((v << 8) | (v >> 8));
}

// True for the word-little-endian orders (1, 3).
bool words_le(Endianness e)
{
  return e == Endianness::WordsLeBytesBe || e == Endianness::WordsLeBytesLe;
}

// True for the byte-little-endian orders (2, 3).
bool bytes_le(Endianness e)
{
  return e == Endianness::WordsBeBytesLe || e == Endianness::WordsLeBytesLe;
}

// Bits the value occupies: the bit field, or the whole width.
uint8_t value_bits(const ValueFormat &f)
{
  return f.field_width > 0 ? f.field_width : f.width_bits;
}

// Integer `v` divided by the divisor: exact when v * 10^scale fits int64 and divides by num (integer results stay
// integers, no float drift); otherwise in double.
double divide_int(int64_t v, const Divisor &d)
{
  const int64_t p = pow10(d.scale);
  const int64_t limit = INT64_MAX / p;
  if (v <= limit && v >= -limit)
  {
    const int64_t t = v * p;
    return t % d.num == 0 ? static_cast<double>(t / d.num) : static_cast<double>(t) / static_cast<double>(d.num);
  }
  return static_cast<double>(v) * static_cast<double>(p) / static_cast<double>(d.num);
}

// Unsigned `v`: through divide_int() while it fits int64.
double divide_uint(uint64_t v, const Divisor &d)
{
  if (v <= static_cast<uint64_t>(INT64_MAX))
  {
    return divide_int(static_cast<int64_t>(v), d);
  }
  return static_cast<double>(v) * static_cast<double>(pow10(d.scale)) / static_cast<double>(d.num);
}

// The float of the raw word (32: single, 64: double).
double raw_to_float(uint64_t raw, uint8_t width)
{
  if (width == 32)
  {
    const uint32_t w = static_cast<uint32_t>(raw);
    float f = 0;
    std::memcpy(&f, &w, sizeof f);
    return f;
  }
  double d = 0;
  std::memcpy(&d, &raw, sizeof d);
  return d;
}

// Raw word of a float value (32: single, 64: double).
uint64_t float_to_raw(double v, uint8_t width)
{
  if (width == 32)
  {
    const float f = static_cast<float>(v);
    uint32_t w = 0;
    std::memcpy(&w, &f, sizeof w);
    return w;
  }
  uint64_t raw = 0;
  std::memcpy(&raw, &v, sizeof raw);
  return raw;
}

// `x` rounded into an integer of `bits` bits (two's complement for signed); false outside the range.
bool round_to_bits(double x, bool is_signed, uint8_t bits, uint64_t &out)
{
  if (!std::isfinite(x))
  {
    return false;
  }
  const double r = std::nearbyint(x);
  if (is_signed)
  {
    const double lo = bits >= 64 ? -kTwo63 : -std::ldexp(1.0, bits - 1);
    const double hi = bits >= 64 ? kTwo63 : std::ldexp(1.0, bits - 1);
    if (r < lo || r >= hi)
    {
      return false;
    }
    out = static_cast<uint64_t>(static_cast<int64_t>(r)) & mask_of(bits);
    return true;
  }
  const double hi = bits >= 64 ? kTwo64 : std::ldexp(1.0, bits);
  if (r < 0 || r >= hi)
  {
    return false;
  }
  out = static_cast<uint64_t>(r);
  return true;
}

} // namespace

// Sign, integer digits, optional fraction; the fraction digits become the scale.
bool parse_divisor(const char *text, Divisor &out)
{
  if (text == nullptr || std::strlen(text) > kDivisorTextMax)
  {
    return false;
  }
  const char *p = text;
  const bool negative = *p == '-';
  p += negative ? 1 : 0;
  int64_t num = 0;
  uint8_t digits = 0;
  uint8_t scale = 0;
  bool dot = false;
  for (; *p != '\0'; ++p)
  {
    if (*p == '.' && !dot)
    {
      dot = true;
      continue;
    }
    if (*p < '0' || *p > '9' || digits >= kDivisorMaxDigits || (dot && scale >= kDivisorMaxScale))
    {
      return false;
    }
    num = num * 10 + (*p - '0');
    ++digits;
    scale = static_cast<uint8_t>(scale + (dot ? 1 : 0));
  }
  if (digits == 0 || num == 0)
  {
    return false;
  }
  out.num = negative ? -num : num;
  out.scale = scale;
  return true;
}

// 16 bits per register.
uint8_t register_count(uint8_t width_bits)
{
  return width_bits == 16 || width_bits == 32 || width_bits == 48 || width_bits == 64
             ? static_cast<uint8_t>(width_bits / kRegisterBits)
             : 0;
}

// Ranges of the OM features plus the codec's float rule.
bool format_valid(const ValueFormat &f)
{
  if (register_count(f.width_bits) == 0 || static_cast<uint8_t>(f.type) > 2 || static_cast<uint8_t>(f.endian) > 3 ||
      f.divisor.num == 0 || f.divisor.scale > kDivisorMaxScale)
  {
    return false;
  }
  if (f.field_width > 0 && f.field_pos + f.field_width > f.width_bits)
  {
    return false;
  }
  return f.type != DataType::Float || ((f.width_bits == 32 || f.width_bits == 64) && f.field_width == 0);
}

// Register k of the reordered sequence is regs[n-1-k] with the words little endian.
uint64_t registers_to_raw(const uint16_t *regs, const ValueFormat &f)
{
  const uint8_t n = register_count(f.width_bits);
  uint64_t raw = 0;
  for (uint8_t k = 0; k < n; ++k)
  {
    const uint16_t w = regs[words_le(f.endian) ? n - 1 - k : k];
    raw = (raw << kRegisterBits) | (bytes_le(f.endian) ? swap16(w) : w);
  }
  return raw;
}

// Inverse of registers_to_raw.
void raw_to_registers(uint64_t raw, const ValueFormat &f, uint16_t *regs)
{
  const uint8_t n = register_count(f.width_bits);
  for (uint8_t k = 0; k < n; ++k)
  {
    const uint16_t w = static_cast<uint16_t>((raw >> (kRegisterBits * (n - 1 - k))) & 0xFFFF);
    regs[words_le(f.endian) ? n - 1 - k : k] = bytes_le(f.endian) ? swap16(w) : w;
  }
}

// Raw word, field, type, divisor.
bool decode(const uint16_t *regs, const ValueFormat &f, double &out)
{
  if (!format_valid(f))
  {
    return false;
  }
  uint64_t raw = registers_to_raw(regs, f);
  if (f.field_width > 0)
  {
    raw = (raw >> f.field_pos) & mask_of(f.field_width);
  }
  const uint8_t bits = value_bits(f);
  if (f.type == DataType::Float)
  {
    out = raw_to_float(raw, f.width_bits) * static_cast<double>(pow10(f.divisor.scale)) /
          static_cast<double>(f.divisor.num);
    return true;
  }
  if (f.type == DataType::Signed && bits < 64 && (raw & (1ull << (bits - 1))) != 0)
  {
    raw |= ~mask_of(bits); // sign extension
  }
  out = f.type == DataType::Signed ? divide_int(static_cast<int64_t>(raw), f.divisor) : divide_uint(raw, f.divisor);
  return true;
}

// Value times divisor, rounded (integers), merged into the field.
bool encode(double value, const ValueFormat &f, uint64_t current, uint16_t *regs)
{
  if (!format_valid(f))
  {
    return false;
  }
  const double scaled = value * static_cast<double>(f.divisor.num) / static_cast<double>(pow10(f.divisor.scale));
  uint64_t raw = 0;
  if (f.type == DataType::Float)
  {
    raw = float_to_raw(scaled, f.width_bits);
  }
  else
  {
    const uint8_t bits = value_bits(f);
    uint64_t v = 0;
    if (!round_to_bits(scaled, f.type == DataType::Signed, bits, v))
    {
      return false;
    }
    raw = f.field_width > 0
              ? (current & ~(mask_of(bits) << f.field_pos)) | (v << f.field_pos)
              : v;
  }
  raw_to_registers(raw & mask_of(f.width_bits), f, regs);
  return true;
}

} // namespace modbus_rtu
