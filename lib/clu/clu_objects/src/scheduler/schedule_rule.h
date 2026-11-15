#pragma once

// Purpose: pure logic of the Scheduler (Harmonogram, class 16) rule, also used by the hidden Scheduler of every
// Thermostat: the Data string decoder with the CLU return codes and partial updates (`parseRule`), the value
// formula (`lHarmonogramClass__val`) and the 15-minute position of a local time (`compute_current_position`).
// Behaviour of CLU 5.15.24 (N:119740-120115, parseRule FUN_000a2e94 N:120007, dictionary img 0x20d90).
// No Lua, no clock: callers pass the data in.  Any thread; the functions keep no state.
// Invariants: a Rule holds the raw 16-bit slot values exactly as the CLU stores them (no scaling, no rounding);
// the value is computed on read, so Scheduler and Thermostat values equal the CLU float.

#include <cstddef>
#include <cstdint>
#include <ctime>

namespace clu_objects::scheduler
{

// 15-minute slots of one week (7 x 24 x 4).
inline constexpr std::size_t kSlots = 672;
// Exact length of a Data string: 672 pairs, offset sign and 2 digits, operator and 2 digits (LHARM_STRLEN).
inline constexpr std::size_t kDataLen = 1350;
// Positions of the tail fields in a Data string.
inline constexpr std::size_t kOffsetSignPos = 1344;
inline constexpr std::size_t kMulSignPos = 1347;

// Return codes of a Data set (lHarmonogramClass_Data N:119897 / parseRule N:120007).
inline constexpr int kCodeLength = 101;
inline constexpr int kCodePairBase = 2001;
inline constexpr int kCodeOffsetDigit = 3001;
inline constexpr int kCodeOffsetSign = 3002;
inline constexpr int kCodeMulDigit = 3003;
inline constexpr int kCodeOperator = 3004;
inline constexpr int kCodeMulZero = 3005;

// Decoded rule: raw slot values, offset, multiplier/divisor and the operator.  Zero on a fresh object.
struct Rule
{
  std::uint16_t slots[kSlots] = {};
  std::int32_t offset = 0;
  std::int32_t mul_div = 0;
  bool multiply = false;
};

// Value of byte `b` in the CLU dictionary lookup `lDict128_dec_map[b - ' ']` (img 0x20d90), including the bytes
// the CLU reads outside the 96 table entries (below 32: the 32 bytes before the table; 0xF8..0xFF: the bytes
// after it, H-6).  0xFF = invalid character.
std::uint8_t dict_value(unsigned char b);

// Parses the kDataLen bytes of `data` into `rule` in the CLU order: pairs 0..671 (each slot cleared first, a
// byte below 32 or an invalid character gives 2001 + pair), then offset (3001 digits, 3002 sign), then
// multiplier (3003 digits, stored before 3005 for 0, 3004 operator).  Everything written before a failure
// stays written.  Returns 0 on success, otherwise the CLU code.
int parse_rule(const char *data, Rule &rule);

// Value of raw slot value `raw` (lHarmonogramClass__val): the unsigned sum raw + offset, multiplied (uint32
// product) or divided by mul_div in double, returned as the CLU float (mul_div 0 with divide gives inf or NaN).
float rule_value(std::uint32_t raw, const Rule &rule);

// 15-minute position of a local time: tm_wday * 96 + tm_hour * 4 + tm_min / 15 (0 = Sunday 00:00, 0..671).
int position(const std::tm &local);

} // namespace clu_objects::scheduler
