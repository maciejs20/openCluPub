#pragma once

// Purpose: pure decisions of the Thermostat (class 18) of CLU 5.15.24: fixed-point conversions of the set
// points, hysteresis and heat-up value, the current set point, the Mode value, the heating function with the
// hysteresis phases (`interpret`, img 0xa5c20), the output events, the heat-up minute step and the text of a
// `%v` value (ReadableResult, us:320).  No Lua and no clock; the Thermostat plugin feeds them its fields.
// Any thread; no state.
// Invariants: set points are int32 °C x 1000, hysteresis and outputs uint32 x 1000, the heat-up value uint16 x
// 1000 (low 16 bits); conversions truncate like the CLU, float -> unsigned saturates (VCVT).

#include <cstddef>
#include <cstdint>

namespace clu_objects::thermostat::logic
{

// Flag bits of the Thermostat (`flags` byte, N:121876).
inline constexpr std::uint8_t kFlagAuto = 0x80;
inline constexpr std::uint8_t kFlagActive = 0x40;
inline constexpr std::uint8_t kFlagCtrlDir = 0x08;
inline constexpr std::uint8_t kFlagHoliday = 0x04;

// Init and Create defaults (N:121876 0x55f0 / 0x1b58, N:121898 hysteresis 2000).
inline constexpr std::int32_t kDefaultNormal = 22000;
inline constexpr std::int32_t kDefaultHoliday = 7000;
inline constexpr std::uint32_t kDefaultHysteresis = 2000;
// Stored OutputType value of AUTO (-1 set); only stored 1 is analogue (lTermostatClass_IsOutAnalog N:121177).
inline constexpr std::uint8_t kOutputAuto = 3;
inline constexpr std::uint8_t kOutputAnalog = 1;
// WRONG_TEMPERATURE_VALUE of a source (img 0xa6440).
inline constexpr float kWrongTemperature = -255.0f;

// PointValue set: (int32)(v * 1000.0) in double, truncated (saturating at the int32 range).
std::int32_t point_to_fixed(double v);
// HolidayModeValue set: (int32)((float)v * 1000.0f), truncated.
std::int32_t holiday_to_fixed(double v);
// Hysteresis set: (uint32)((float)v * 1000.0f); a negative value gives 0.
std::uint32_t hysteresis_to_fixed(double v);
// HeatUp / Mode 3 value: low 16 bits of (int32)((float)v * 1000.0f) (-1 -> 64536).
std::uint16_t heatup_to_fixed(double v);
// float -> uint32 as VCVT.U32.F32: negative and NaN give 0, above the range 4294967295.
std::uint32_t float_to_u32(float v);
// double -> uint32 as VCVT.U32.F64 (__aeabi_d2uiz): negative and NaN give 0, above the range 4294967295.
std::uint32_t double_to_u32(double v);
// double -> int32 as VCVT.S32.F64: truncation, saturating, NaN 0.
std::int32_t double_to_i32(double v);
// Fixed-point getter: x * 1.0 / 1000.0.
double fixed_to_double(double x);

// Current set point (lTermostat_GetCurrentSetPoint, N:120768): the schedule value in AUTO with a hidden
// Scheduler, else NORMAL; plus a non-zero heat-up value; HOLIDAY overrides both.  A C float.
float current_set_point(std::int32_t normal, std::int32_t holiday, std::uint8_t flags, bool has_schedule,
                        float schedule_value, std::uint16_t heatup_value);

// Mode get: heat-up value set -> 3, HOLIDAY -> 1, AUTO -> 2, else 0.
int mode_of(std::uint8_t flags, std::uint16_t heatup_value);

// heating(phase) of the CLU (img 0xa5c20) with set point `sp`, input `in` and hysteresis `h` (x 1000): the
// analogue ramp spans h/2 on each side of sp; the binary output switches at sp +/- h/2 (strict).
float heating(bool phase, bool analog, float in, float sp, std::uint32_t h);

// interpret(): hysteresis 0 when skip_hyst was set (and clears it), the heating output of the current phase,
// the phase change at 0 / 1, then the cooling inversion `1 - out` for CTRL_DIR.  Updates the two flags.
float interpret(bool &before_hyst, bool &skip_hyst, bool analog, bool cooling, float in, float sp,
                std::uint32_t hysteresis);

// Output event of an output step (lTermostatClass_handleOutputEvents, N:120730).
enum class OutEvent : std::uint8_t
{
  None,
  On,
  Off,
};

// OnOutOn for 0 -> non-zero; OnOutOff for non-zero -> 0, or on the first evaluation after a restore with
// ACTIVE (off_event_on_init); `old_fixed` is CONTROL_OUTPUT before the step.
OutEvent output_event(float out, std::uint32_t old_fixed, bool off_event_on_init);

// Heat-up minute step (FUN_000a5f9c): minutes 0 -> value 0 and true (notify); otherwise one minute less and
// false.
bool heatup_step(std::uint16_t &value, std::uint16_t &minutes);

// Text of value `v` for `%v` (luaHlp_ReadableResult of a float widened to double): integral -> "%lld",
// otherwise "%.2f".  Returns the length written (0 when `cap` is 0).
std::size_t readable_float(float v, char *out, std::size_t cap);

// Position of the first "%v" in `text` (the one a Control text substitutes), or nullptr when there is none.
const char *find_v(const char *text);

} // namespace clu_objects::thermostat::logic
