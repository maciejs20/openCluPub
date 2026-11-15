// Purpose: Scheduler rule logic (class 16 and the hidden Scheduler of a Thermostat): dictionary lookup, Data
// parser with the CLU codes, value formula and week position.  Pure functions, see schedule_rule.h.

#include "scheduler/schedule_rule.h"

namespace clu_objects::scheduler
{
namespace
{

// The CLU lookup `lDict128_dec_map[byte - ' ']` for every byte value (img 0x20d70..0x20e6f, 5.15.24).  Entries
// 0x20..0xF7 are the dictionary (0xFF = invalid); 0x00..0x1F are the 32 bytes before it and 0xF8..0xFF the 8 bytes
// after it, which the CLU reads for such bytes (no range check; hypothesis H-6, OM never sends them).
constexpr std::uint8_t kDict[256] = {
    37,  100, 10,  0,   91,  76,  95,  72,  65,  82,  77,  93,  32,  9,   32,  77,  // 0x00..0x0F
    117, 108, 116, 105, 112, 108, 105, 101, 114, 61,  32,  37,  100, 10,  0,   0,   // 0x10..0x1F
    62,  63,  255, 64,  65,  255, 255, 255, 66,  67,  68,  69,  70,  71,  72,  73,  // 0x20..0x2F
    0,   1,   2,   3,   4,   5,   6,   7,   8,   9,   74,  75,  76,  77,  78,  79,  // 0x30..0x3F
    80,  36,  37,  38,  39,  40,  41,  42,  43,  44,  45,  46,  47,  48,  49,  50,  // 0x40..0x4F
    51,  52,  53,  54,  55,  56,  57,  58,  59,  60,  61,  81,  255, 82,  83,  84,  // 0x50..0x5F
    85,  10,  11,  12,  13,  14,  15,  16,  17,  18,  19,  20,  21,  22,  23,  24,  // 0x60..0x6F
    25,  26,  27,  28,  29,  30,  31,  32,  33,  34,  35,  86,  87,  88,  89,  255, // 0x70..0x7F
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, // 0x80..0x8F
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, // 0x90..0x9F
    255, 255, 255, 255, 255, 255, 255, 90,  255, 91,  255, 92,  93,  255, 94,  255, // 0xA0..0xAF
    95,  96,  255, 255, 255, 97,  98,  255, 255, 255, 255, 99,  255, 255, 255, 255, // 0xB0..0xBF
    255, 100, 101, 255, 102, 255, 255, 103, 255, 104, 255, 105, 255, 106, 107, 255, // 0xC0..0xCF
    255, 255, 255, 108, 109, 255, 110, 111, 255, 255, 112, 255, 113, 114, 255, 115, // 0xD0..0xDF
    255, 116, 117, 255, 118, 255, 255, 119, 255, 120, 255, 121, 255, 122, 123, 255, // 0xE0..0xEF
    255, 255, 255, 124, 125, 255, 126, 127, 101, 46,  10,  0,   125, 46,  10,  0,   // 0xF0..0xFF
};

// Invalid-character marker of the dictionary.
constexpr std::uint8_t kInvalid = 0xFF;
// Lowest byte the pair loop accepts before the lookup (`< 0x20` check, N:120018-120030).
constexpr unsigned char kFirstPrintable = 0x20;
// Base of the two-character numbers (`* 0x5a`).
constexpr std::uint32_t kBase = 90;
// Positions per day and per hour of the week position.
constexpr int kPerDay = 96;
constexpr int kPerHour = 4;
constexpr int kMinutesPerSlot = 15;

// Byte `i` of `data` as unsigned (the CLU compares and indexes unsigned bytes).
unsigned char byte_at(const char *data, std::size_t i)
{
  return static_cast<unsigned char>(data[i]);
}

// Decodes pair `k` into rule.slots[k] (cleared first; on the second invalid character the slot keeps d0 * 90).
// Returns false on any error.
bool parse_pair(const char *data, std::size_t k, Rule &rule)
{
  const std::size_t i = k * 2;
  rule.slots[k] = 0;
  // Both bytes are checked for < 32 before either lookup.
  if (byte_at(data, i) < kFirstPrintable || byte_at(data, i + 1) < kFirstPrintable)
  {
    return false;
  }
  const std::uint8_t d0 = dict_value(byte_at(data, i));
  if (d0 == kInvalid)
  {
    return false;
  }
  rule.slots[k] = static_cast<std::uint16_t>(d0 * kBase);
  const std::uint8_t d1 = dict_value(byte_at(data, i + 1));
  if (d1 == kInvalid)
  {
    return false;
  }
  rule.slots[k] = static_cast<std::uint16_t>(rule.slots[k] + d1);
  return true;
}

// Two-character number at `pos` of the tail (no < 32 check there, N:120059); false when a character is invalid.
bool tail_number(const char *data, std::size_t pos, std::uint32_t &value)
{
  const std::uint8_t d0 = dict_value(byte_at(data, pos));
  const std::uint8_t d1 = dict_value(byte_at(data, pos + 1));
  if (d0 == kInvalid || d1 == kInvalid)
  {
    return false;
  }
  value = d0 * kBase + d1;
  return true;
}

// Offset part of the tail; 0 or the CLU code.  The offset is stored only with a valid sign.
int parse_offset(const char *data, Rule &rule)
{
  std::uint32_t value = 0;
  if (!tail_number(data, kOffsetSignPos + 1, value))
  {
    return kCodeOffsetDigit;
  }
  const char sign = data[kOffsetSignPos];
  if (sign == '-')
  {
    rule.offset = -static_cast<std::int32_t>(value);
    return 0;
  }
  if (sign == '+')
  {
    rule.offset = static_cast<std::int32_t>(value);
    return 0;
  }
  return kCodeOffsetSign;
}

// Multiplier part of the tail; 0 or the CLU code.  mul_div is stored before the 0 and operator checks.
int parse_mul_div(const char *data, Rule &rule)
{
  std::uint32_t value = 0;
  if (!tail_number(data, kMulSignPos + 1, value))
  {
    return kCodeMulDigit;
  }
  rule.mul_div = static_cast<std::int32_t>(value);
  if (value == 0)
  {
    return kCodeMulZero;
  }
  const char op = data[kMulSignPos];
  if (op == ':')
  {
    rule.multiply = false;
    return 0;
  }
  if (op == '*')
  {
    rule.multiply = true;
    return 0;
  }
  return kCodeOperator;
}

} // namespace

// Dictionary value of byte `b` (0xFF = invalid).
std::uint8_t dict_value(unsigned char b)
{
  return kDict[b];
}

// Parses a Data string in the CLU order; 0 or the first error code, partial writes kept.
int parse_rule(const char *data, Rule &rule)
{
  for (std::size_t k = 0; k < kSlots; ++k)
  {
    if (!parse_pair(data, k, rule))
    {
      return kCodePairBase + static_cast<int>(k);
    }
  }
  const int offset_code = parse_offset(data, rule);
  if (offset_code != 0)
  {
    return offset_code;
  }
  return parse_mul_div(data, rule);
}

// Value of a raw slot value as the CLU float: unsigned sum, uint32 product or double quotient.
float rule_value(std::uint32_t raw, const Rule &rule)
{
  const std::uint32_t sum = raw + static_cast<std::uint32_t>(rule.offset);
  if (rule.multiply)
  {
    return static_cast<float>(sum * static_cast<std::uint32_t>(rule.mul_div));
  }
  return static_cast<float>(static_cast<double>(sum) / (1.0 * static_cast<double>(rule.mul_div)));
}

// Week position of a local time (0 = Sunday 00:00..00:14).
int position(const std::tm &local)
{
  return local.tm_wday * kPerDay + local.tm_hour * kPerHour + local.tm_min / kMinutesPerSlot;
}

} // namespace clu_objects::scheduler
