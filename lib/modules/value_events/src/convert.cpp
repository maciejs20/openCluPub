// Number conversions of the original firmware (see convert.h).

#include "convert.h"

#include "clu_number.h"

namespace grenton::value_events::detail
{

// Truncates toward zero and saturates to the uint32 range; NaN gives 0 (clu_d2uiz).
std::uint32_t to_u32(double x)
{
  return grenton::runtime::clu_d2uiz(x);
}

// Truncates to int32 with saturation (VCVT.S32, clu_d2iz), then keeps the low 16 bits like the STRH of the CLU.
std::int16_t to_i16(double x)
{
  const std::int32_t whole = grenton::runtime::clu_d2iz(x);
  return static_cast<std::int16_t>(static_cast<std::uint16_t>(static_cast<std::uint32_t>(whole) & 0xffffu));
}

} // namespace grenton::value_events::detail
