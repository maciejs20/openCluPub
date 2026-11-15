#pragma once

// Number conversions of the CLU 5.15.24 runtime (Cortex-M4, IAR) used by the SmartPanel object setters and
// getters: the AEABI helpers __aeabi_d2iz (double -> int32), __aeabi_d2uiz (double -> uint32) and the VCVT
// instructions vcvt.u32.f32 / vcvt.s32.f32 truncate toward zero and saturate instead of being undefined, so the
// panel reproduces that through clu_number.h (a plain static_cast of an out-of-range double is undefined
// behaviour in C++).
// clu_tenths_to_number() is the getter path ui2d -> ddiv 10.0 -> d2f -> f2d of lSensClass; print_float_text() is the
// text the CLU builds for PANEL PrintFloat.
// Evidence: build/spec-smartpanel-objects.md section 0 (IMG 0x17944, 0x17970, 0x179b0, 0x5856c, 0xc4850).
//
// Pure inline functions, no state; callable from any thread.

#include "clu_number.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace smartpanel
{

// The double conversions are the shared ones of clu_number.h.
using grenton::runtime::clu_d2iz;
using grenton::runtime::clu_d2uiz;

// vcvt.u32.f32: float to uint32, truncating; negative and NaN give 0, 2^32 and above give 0xFFFFFFFF.
inline std::uint32_t clu_f2u32(float v)
{
  return clu_d2uiz(static_cast<double>(v));
}

// vcvt.s32.f32: float to int32, truncating and saturating; NaN gives 0.
inline std::int32_t clu_f2s32(float v)
{
  return clu_d2iz(static_cast<double>(v));
}

// Getter of a tenths field: (double)(float)((double)raw / 10.0) – the raw value is unsigned (__aeabi_ui2d).
inline double clu_tenths_to_number(std::uint32_t raw)
{
  return static_cast<double>(static_cast<float>(static_cast<double>(raw) / 10.0));
}

// atoi() of the CLU libc taken to the low byte, as method_set_object_id does for a page that is not a
// thermostat page: optional white space, optional sign, decimal digits up to the first other character.
// The value is accumulated like strtol with a 32-bit long (saturating at INT32_MIN / INT32_MAX; hipoteza Z-207
// for texts beyond the int32 range), then cast to uint8.
inline std::uint8_t clu_atoi_u8(const char *text)
{
  if (text == nullptr)
  {
    return 0u;
  }
  const char *p = text;
  while (*p == ' ' || (*p >= '\t' && *p <= '\r'))
  {
    ++p;
  }
  bool negative = false;
  if (*p == '+' || *p == '-')
  {
    negative = (*p == '-');
    ++p;
  }
  // Magnitude limited to 2^31 so both saturation ends are reachable without overflow.
  constexpr std::int64_t kLimit = 2147483648LL;
  std::int64_t magnitude = 0;
  while (*p >= '0' && *p <= '9')
  {
    magnitude = magnitude * 10 + (*p - '0');
    if (magnitude > kLimit)
    {
      magnitude = kLimit;
    }
    ++p;
  }
  std::int64_t value = negative ? -magnitude : magnitude;
  if (value > INT32_MAX)
  {
    value = INT32_MAX;
  }
  return static_cast<std::uint8_t>(static_cast<std::uint32_t>(static_cast<std::int32_t>(value)) & 0xFFu);
}

// Text buffer of PrintFloat on the CLU (FUN_000419be(buf, 0x1e, ...), 5.15.24 IMG 0xae1a0).
constexpr std::size_t kPrintFloatTextCap = 30u;

// Text of PrintFloat like the CLU: precision 0 -> "%d" of d2iz(num), 1 -> "%.1f", any other -> "%.2f"
// (IMG 0xae1a0, formats 0xae288 / 0x21bac / 0x21bb4), cut to `cap` - 1 characters.
inline void print_float_text(double num, std::uint32_t precision, char *out, std::size_t cap)
{
  if (precision == 0u)
  {
    std::snprintf(out, cap, "%d", static_cast<int>(clu_d2iz(num)));
  }
  else if (precision == 1u)
  {
    std::snprintf(out, cap, "%.1f", num);
  }
  else
  {
    std::snprintf(out, cap, "%.2f", num);
  }
}

} // namespace smartpanel
