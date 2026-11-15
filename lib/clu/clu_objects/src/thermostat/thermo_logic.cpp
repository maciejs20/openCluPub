// Purpose: pure Thermostat decisions of CLU 5.15.24 (fixed-point conversions, current set point, Mode, heating
// with hysteresis, output events, heat-up step, `%v` text).  See thermo_logic.h.

#include "thermostat/thermo_logic.h"

#include "clu_number.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

namespace clu_objects::thermostat::logic
{
namespace
{

// Fixed-point scale of set points, hysteresis and outputs (STEPS_PER_1C, CONTROL_STEPS).
constexpr double kSteps = 1000.0;
constexpr float kStepsF = 1000.0f;
// Ramp factor of the analogue output: (in - sp) * 2000 / h spans h/2 (img 0xa5c20).
constexpr float kRampF = 2000.0f;
// Half of the hysteresis per 1000 steps: h * 0.0005 (img 0xa5c20).
constexpr double kHalfStep = 0.0005;
// Mode values of the Mode getter.
constexpr int kModeManual = 0;
constexpr int kModeHoliday = 1;
constexpr int kModeAuto = 2;
constexpr int kModeHeatUp = 3;

} // namespace

// PointValue set conversion.
std::int32_t point_to_fixed(double v)
{
  return double_to_i32(v * kSteps);
}

// HolidayModeValue set conversion (float product).
std::int32_t holiday_to_fixed(double v)
{
  return double_to_i32(static_cast<double>(static_cast<float>(v) * kStepsF));
}

// Hysteresis set conversion (float product, unsigned).
std::uint32_t hysteresis_to_fixed(double v)
{
  return float_to_u32(static_cast<float>(v) * kStepsF);
}

// Heat-up value conversion: low 16 bits of the int32 product.
std::uint16_t heatup_to_fixed(double v)
{
  const std::int32_t whole = double_to_i32(static_cast<double>(static_cast<float>(v) * kStepsF));
  return static_cast<std::uint16_t>(static_cast<std::uint32_t>(whole) & 0xFFFFu);
}

// float -> uint32 with the saturation of the ARM conversion.
std::uint32_t float_to_u32(float v)
{
  return double_to_u32(static_cast<double>(v));
}

// double -> uint32 with the saturation of the ARM conversion (clu_d2uiz).
std::uint32_t double_to_u32(double v)
{
  return grenton::runtime::clu_d2uiz(v);
}

// double -> int32 with the saturation of the ARM conversion (clu_d2iz).
std::int32_t double_to_i32(double v)
{
  return grenton::runtime::clu_d2iz(v);
}

// Fixed-point getter: x * 1.0 / 1000.0.
double fixed_to_double(double x)
{
  return x * 1.0 / kSteps;
}

// Current set point: schedule or NORMAL, heat-up added in double, HOLIDAY last.
float current_set_point(std::int32_t normal, std::int32_t holiday, std::uint8_t flags, bool has_schedule,
                        float schedule_value, std::uint16_t heatup_value)
{
  float sp = ((flags & kFlagAuto) != 0 && has_schedule)
                 ? schedule_value
                 : static_cast<float>(fixed_to_double(static_cast<double>(normal)));
  if (heatup_value != 0)
  {
    sp = static_cast<float>(static_cast<double>(sp) + fixed_to_double(static_cast<double>(heatup_value)));
  }
  if ((flags & kFlagHoliday) != 0)
  {
    sp = static_cast<float>(fixed_to_double(static_cast<double>(holiday)));
  }
  return sp;
}

// Mode getter priority: heat-up > holiday > auto > manual.
int mode_of(std::uint8_t flags, std::uint16_t heatup_value)
{
  if (heatup_value != 0)
  {
    return kModeHeatUp;
  }
  if ((flags & kFlagHoliday) != 0)
  {
    return kModeHoliday;
  }
  if ((flags & kFlagAuto) != 0)
  {
    return kModeAuto;
  }
  return kModeManual;
}

// heating(phase): ramp or binary switch around sp with the half hysteresis.
float heating(bool phase, bool analog, float in, float sp, std::uint32_t h)
{
  const double half = static_cast<double>(h) * kHalfStep;
  if (phase)
  {
    if (analog && in > sp)
    {
      const double ramp = 1.0 - static_cast<double>((in - sp) * kRampF) / (static_cast<double>(h) * 1.0);
      const float out = static_cast<float>(ramp);
      // <= 0 and NaN (h = 0 and in == sp is excluded by in > sp, but 0 * inf is not) give 0.
      return out > 0.0f ? out : 0.0f;
    }
    return static_cast<double>(in) > static_cast<double>(sp) + half ? 0.0f : 1.0f;
  }
  if (analog && in < sp)
  {
    const double ramp = static_cast<double>((sp - in) * kRampF) / (static_cast<double>(h) * 1.0);
    const float out = static_cast<float>(ramp);
    return out >= 1.0f ? 1.0f : out;
  }
  return static_cast<double>(in) < static_cast<double>(sp) - half ? 1.0f : 0.0f;
}

// interpret(): the output of the current hysteresis phase and the phase change, then the cooling inversion.
float interpret(bool &before_hyst, bool &skip_hyst, bool analog, bool cooling, float in, float sp,
                std::uint32_t hysteresis)
{
  const std::uint32_t h = skip_hyst ? 0u : hysteresis;
  skip_hyst = false;
  float out = 0.0f;
  if (before_hyst)
  {
    out = heating(true, analog, in, sp, h);
    if (out == 0.0f)
    {
      before_hyst = false;
    }
  }
  else
  {
    out = heating(false, analog, in, sp, h);
    if (out == 1.0f)
    {
      before_hyst = true;
    }
  }
  if (cooling)
  {
    out = static_cast<float>(1.0 - static_cast<double>(out));
  }
  return out;
}

// Output event of a step: on for a rise from 0, off for a fall to 0 or the first step after a restore.
OutEvent output_event(float out, std::uint32_t old_fixed, bool off_event_on_init)
{
  const double old = fixed_to_double(static_cast<double>(old_fixed));
  if (out != 0.0f && old == 0.0)
  {
    return OutEvent::On;
  }
  if ((out == 0.0f && old > 0.0) || off_event_on_init)
  {
    return OutEvent::Off;
  }
  return OutEvent::None;
}

// Heat-up minute step: clears the value when no minutes are left, else counts one minute down.
bool heatup_step(std::uint16_t &value, std::uint16_t &minutes)
{
  if (minutes == 0)
  {
    value = 0;
    return true;
  }
  minutes = static_cast<std::uint16_t>(minutes - 1);
  return false;
}

// ReadableResult of a float: integral values as an integer, others with two decimals.
std::size_t readable_float(float v, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return 0;
  }
  const double x = static_cast<double>(v);
  int written = 0;
  // A non-finite value never comes from the thermostat output (0..1); it takes the "%.2f" branch.
  if (std::isfinite(x) && std::floor(x) == x)
  {
    written = std::snprintf(out, cap, "%lld", static_cast<long long>(x));
  }
  else
  {
    written = std::snprintf(out, cap, "%.2f", x);
  }
  if (written < 0)
  {
    out[0] = '\0';
    return 0;
  }
  const std::size_t len = static_cast<std::size_t>(written);
  return len < cap ? len : cap - 1;
}

// First "%v" of `text`, or nullptr.
const char *find_v(const char *text)
{
  return text != nullptr ? std::strstr(text, "%v") : nullptr;
}

} // namespace clu_objects::thermostat::logic
