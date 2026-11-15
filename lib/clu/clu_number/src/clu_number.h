#pragma once

// Purpose: number conversions of the CLU 5.15.24 runtime (Cortex-M4, IAR) shared by grenton_runtime and the object
// libraries above it (clu_objects, gate_objects, value_events, smartpanel_panel, smartpanel_page; the only copy):
// __aeabi_d2iz / vcvt.s32 (double or float to int32), __aeabi_d2uiz / vcvt.u32 (to uint32) and __aeabi_d2ulz (to
// uint64), __aeabi_d2lz (to int64) truncate toward zero and saturate, NaN gives 0 – a plain static_cast of an
// out-of-range double is undefined behaviour in C++; clu_readable_number() is the number text of luaHlp_ReadableResult
// (F-32, Z-588), shared by the Lua engine (grenton_runtime) and the static engine (clu_static_script) so both answer
// the same text. Pure inline functions, no state; callable from any thread.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>

namespace grenton::runtime
{

// __aeabi_d2iz: truncation toward zero, saturated to int32; NaN gives 0.
inline std::int32_t clu_d2iz(double v)
{
  if (std::isnan(v))
  {
    return 0;
  }
  if (v >= 2147483647.0)
  {
    return std::numeric_limits<std::int32_t>::max();
  }
  if (v <= -2147483648.0)
  {
    return std::numeric_limits<std::int32_t>::min();
  }
  return static_cast<std::int32_t>(v);
}

// __aeabi_d2uiz: truncation toward zero; negative and NaN give 0, 2^32 and above give 0xFFFFFFFF.
inline std::uint32_t clu_d2uiz(double v)
{
  if (!(v > 0.0))
  {
    return 0u;
  }
  if (v >= 4294967295.0)
  {
    return std::numeric_limits<std::uint32_t>::max();
  }
  return static_cast<std::uint32_t>(v);
}

// __aeabi_d2ulz: truncation toward zero; negative and NaN give 0, 2^64 and above give UINT64_MAX.
inline std::uint64_t clu_d2ulz(double v)
{
  if (!(v > 0.0))
  {
    return 0u;
  }
  if (v >= 18446744073709551616.0)
  {
    return std::numeric_limits<std::uint64_t>::max();
  }
  return static_cast<std::uint64_t>(v);
}

// __aeabi_d2lz: truncation toward zero; NaN gives 0, 2^63 and above (also +inf) give INT64_MAX, -2^63 and below (also
// -inf) give INT64_MIN.
inline std::int64_t clu_d2lz(double v)
{
  if (std::isnan(v))
  {
    return 0;
  }
  if (v >= 9223372036854775808.0)
  {
    return std::numeric_limits<std::int64_t>::max();
  }
  if (v <= -9223372036854775808.0)
  {
    return std::numeric_limits<std::int64_t>::min();
  }
  return static_cast<std::int64_t>(v);
}

// A number as luaHlp_ReadableResult writes it (useful-asm.txt 0x3cc96-0x3cd0e, Z-588): an integral value
// (floor(f) == f, also +-inf; NaN fails the compare) as "%lld" of clu_d2lz, anything else as "%.2f". The caller
// passes lua_tonumber of the value, so a Lua integer takes the same double path as on the CLU (2^53 + 1 is written
// 9007199254740992). Returns the snprintf result for `out` of `cap` bytes.
inline int clu_readable_number(double f, char *out, std::size_t cap)
{
  if (std::floor(f) == f)
  {
    return std::snprintf(out, cap, "%lld", static_cast<long long>(clu_d2lz(f)));
  }
  return std::snprintf(out, cap, "%.2f", f);
}

} // namespace grenton::runtime
