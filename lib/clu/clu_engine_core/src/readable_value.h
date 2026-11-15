#pragma once

// Purpose: luaHlp_ReadableResult of the CLU (docs/grenton.md F-32) without Lua: one value written as the text of a
// req: answer, of a client report entry and of a fetchValues piece.  The one formatter of both engines: the Lua engine
// (grenton_runtime readable_result) maps a Lua value to a ReadableValue, the static engine (clu_static_script
// req_answer) maps its parsed value.
//   - Number: an integral value (also a float such as 2.0, 1e15 or +-inf) as %lld of the int64 saturated like the
//     CLU's __aeabi_d2lz, any other as %.2f (Z-588, clu_readable_number of clu_number);
//   - Boolean "true"/"false", Nil "nil", String unchanged (no quotes: the callers add them where the CLU does);
//   - Reference (a Lua table, function, userdata, thread) "<type>: <pointer as bare lower-case hex>" (Z-589).
// Pure logic, no state: any thread.

#include <cstddef>
#include <cstdint>

namespace grenton::runtime
{

// Kind of a value for the formatter.
enum class ReadableKind : std::uint8_t
{
  Nil,
  Boolean,
  Number,
  String,
  Reference,
};

// One value to write.  String: `text` with `len` bytes (need not be NUL-terminated).  Reference: `text` is the
// NUL-terminated type name (nullptr = "?") and `pointer` the address.
struct ReadableValue
{
  ReadableKind kind = ReadableKind::Nil;
  bool flag = false;
  double number = 0.0;
  const char *text = nullptr;
  std::size_t len = 0;
  std::uintptr_t pointer = 0;
};

// Nil value.
constexpr ReadableValue readable_nil()
{
  return ReadableValue{};
}

// Boolean value.
constexpr ReadableValue readable_boolean(bool flag)
{
  return ReadableValue{ ReadableKind::Boolean, flag, 0.0, nullptr, 0, 0 };
}

// Number (a Lua integer is passed through the double, like the CLU).
constexpr ReadableValue readable_number(double number)
{
  return ReadableValue{ ReadableKind::Number, false, number, nullptr, 0, 0 };
}

// String of `len` bytes at `text`.
constexpr ReadableValue readable_string(const char *text, std::size_t len)
{
  return ReadableValue{ ReadableKind::String, false, 0.0, text, len, 0 };
}

// Reference with its type name and address.
constexpr ReadableValue readable_reference(const char *type_name, std::uintptr_t pointer)
{
  return ReadableValue{ ReadableKind::Reference, false, 0.0, type_name, 0, pointer };
}

namespace detail
{
// Decimal digits of `v` (at least 1).
constexpr std::size_t decimal_digits(std::uint64_t v)
{
  std::size_t n = 1;
  while (v >= 10)
  {
    v /= 10;
    ++n;
  }
  return n;
}
} // namespace detail

// Longest text of an integral number: the sign and the 19 digits of INT64_MIN (the saturated %lld).
constexpr std::size_t kReadableIntegralMax = 1 + detail::decimal_digits(9223372036854775808ull);
// Longest %.2f text of a number that is not integral: every double of magnitude 2^52 or more is integral, so the
// integer part has at most the digits of 2^52 (rounding to two places cannot pass 2^52); sign, '.', two decimals.
constexpr std::size_t kReadableFractionMax = 1 + detail::decimal_digits(1ull << 52) + 3;
// Longest Lua type name of a Reference ("function", "userdata"; lua_typename) and the hex digits of a pointer.
constexpr std::size_t kReadableTypeNameMax = 8;
constexpr std::size_t kReadablePointerDigits = 2 * sizeof(unsigned long);
// Longest text of any value that is not a String (no NUL): 20 for numbers, 26 for a Reference on a 64-bit host
// (18 on the ESP32), "false" 5, "nil" 3.
constexpr std::size_t kReadableNonTextMax =
  kReadableIntegralMax > kReadableTypeNameMax + 2 + kReadablePointerDigits ? kReadableIntegralMax
                                                                            : kReadableTypeNameMax + 2 +
                                                                                kReadablePointerDigits;
static_assert(kReadableFractionMax <= kReadableIntegralMax, "the integral bound covers every number text");

// Bytes a non-text value of SYSTEM:fetchValues is rendered into (`char rendered[64]` of the Lua engine's
// push_value_piece, grenton_runtime script_load.cpp).  Every non-text value fits with its NUL, so the bound never
// changes an answer (Z-721 closed by this assertion).
constexpr std::size_t kFetchPieceCap = 64;
static_assert(kReadableNonTextMax + 1 <= kFetchPieceCap, "a fetchValues piece always holds a non-text value");

// Room both engines reserve for one non-text value in a client report (the 320 B of the Lua engine, from before
// Z-588; at least kReadableNonTextMax + 1).
constexpr std::size_t kReadableReserve = 320;
static_assert(kReadableNonTextMax + 1 <= kReadableReserve, "the report reserve holds a non-text value");

// Writes `v` into `out` (`cap` bytes, always terminated when cap > 0).  Returns the length, or -1 when `out` is
// nullptr, `cap` is 0 or the text does not fit (then out is "").
int format_readable_value(const ReadableValue &v, char *out, std::size_t cap);

} // namespace grenton::runtime
