#pragma once

// Number conversions of the original firmware, shared by the value_events files: the Cortex-M VCVT
// instructions behind the C casts `(uint_32)double` and `(int16_t)double` saturate instead of being
// undefined, so the panel reproduces that.  Pure functions, any thread.

#include <cstdint>

namespace grenton::value_events::detail
{

// `(uint_32)x` of the CLU: truncation toward zero, saturated to 0..0xffffffff (NaN gives 0).
std::uint32_t to_u32(double x);
// `(int16_t)x` of the CLU: truncation to int32 (saturated), then the low 16 bits.
std::int16_t to_i16(double x);

} // namespace grenton::value_events::detail
