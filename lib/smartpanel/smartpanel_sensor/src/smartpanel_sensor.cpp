// PANELSENSTEMP / PANELSENSLIGHT pure logic: CLU lSensClass conversions and report rule, SmartPanel module
// sampling stage.  Evidence per function: build/spec-smartpanel-objects.md S2-S4 (IMG addresses of CLU 5.15.24,
// SP:sys.c / SP:sensor.c of module 7.0.6).  No hardware, no Lua, no OS.

#include "smartpanel_sensor.h"

#include "clu_convert.h"

namespace smartpanel
{
namespace
{

// Calibration limits of lSensClass (IMG 0xa08f0): the upper test is ">= 100.00001f", the lower "< -100".
constexpr float kCalibUpperTest = 100.00001f;
constexpr float kCalibMax = 100.0f;
constexpr float kCalibMin = -100.0f;
// Sensitivity limits of the setter (IMG 0xa0b34).
constexpr std::uint32_t kSensitivityMin = 100u;
constexpr std::uint32_t kSensitivityUpperTest = 25600u;
constexpr std::uint32_t kSensitivityUpper = 25500u;
// Light range of the module: 0..100.0 % = 0..1000 tenths.
constexpr double kLightMaxPercent = 100.0;

// Appends one step to `plan` (at most three per report).
void add_step(SensorReportPlan &plan, SensorEventId event, double arg = 0.0)
{
  if (plan.count < 3u)
  {
    plan.steps[plan.count] = SensorStep{event, arg};
    ++plan.count;
  }
}

} // namespace

// Threshold / MinValue / MaxValue / CalibTreshold: the float product truncated to uint32 (negative -> 0).
std::uint32_t sensor_tenths_from_set(double v)
{
  return clu_f2u32(static_cast<float>(v) * 10.0f);
}

// Sensitivity: unsigned conversion, then the two clamps in the CLU order.
std::uint32_t sensor_sensitivity_from_set(double v)
{
  std::uint32_t u = clu_d2uiz(v);
  if (u < kSensitivityMin)
  {
    u = kSensitivityMin;
  }
  if (u >= kSensitivityUpperTest)
  {
    u = kSensitivityUpper;
  }
  return u;
}

// Calibration: double multiply, then float, then the clamp of the CLU.
float sensor_calibration_from_set(double v)
{
  const float c = static_cast<float>(v * 10.0);
  if (c >= kCalibUpperTest)
  {
    return kCalibMax;
  }
  if (c < kCalibMin)
  {
    return kCalibMin;
  }
  return c;
}

// Module calibration byte: vcvt.s32 then the low byte as int8 (the clamp keeps it within -100..100).
std::int8_t sensor_module_calibration(float calibration_x10)
{
  return static_cast<std::int8_t>(clu_f2s32(calibration_x10));
}

// Height: int32 conversion, then the low 16 bits.
std::uint16_t sensor_height_from_set(double v)
{
  return static_cast<std::uint16_t>(static_cast<std::uint32_t>(clu_d2iz(v)) & 0xFFFFu);
}

// CalibTreshold: the CLU writes the new value only when the stored one is not 0 (IMG 0xa0868).
void sensor_set_calib_threshold(SensorCluState &s, double v)
{
  const std::uint32_t raw = sensor_tenths_from_set(v);
  if (s.calib_threshold != 0u)
  {
    s.calib_threshold = raw;
  }
}

// Tenths getter: zero test first, then the float-rounded tenths.
double sensor_tenths_get(std::uint32_t raw)
{
  return raw == 0u ? 0.0 : clu_tenths_to_number(raw);
}

// Calibration getter: float divide by 10.
double sensor_calibration_get(float calibration_x10)
{
  return static_cast<double>(calibration_x10 / 10.0f);
}

// lSensClass ISR for one report: equal value -> nothing; range test (unsigned) with the flag; change test with
// the unsigned absolute difference against Threshold.
SensorReportPlan sensor_clu_report(SensorCluState &s, std::uint32_t report)
{
  SensorReportPlan plan;
  if (report == s.value)
  {
    return plan;
  }
  s.value = report;
  if (s.max_value < s.value || s.value < s.min_value)
  {
    add_step(plan, SensorEventId::OutOfRange);
    s.out_of_range = true;
  }
  else if (s.out_of_range)
  {
    add_step(plan, SensorEventId::InRange);
    s.out_of_range = false;
  }
  // (uint32)abs((int32)(new - prev)): the difference wraps like the CLU int32 subtraction.
  const auto diff = static_cast<std::int32_t>(report - s.prev);
  const std::uint32_t magnitude = diff < 0 ? 0u - static_cast<std::uint32_t>(diff) : static_cast<std::uint32_t>(diff);
  if (magnitude >= s.threshold)
  {
    add_step(plan, SensorEventId::ValueChange, clu_tenths_to_number(s.value));
    if (s.prev < s.value)
    {
      add_step(plan, SensorEventId::ValueRise);
    }
    else if (s.value < s.prev)
    {
      add_step(plan, SensorEventId::ValueLower);
    }
    s.prev = s.value;
  }
  return plan;
}

// Temperature sample: float product truncated, plus the int8 calibration; the module clamps a negative to 0.
std::uint16_t sensor_temp_sample(double temp_c, std::int8_t calibration)
{
  const std::int32_t tenths = clu_f2s32(static_cast<float>(temp_c) * 10.0f) + calibration;
  const auto as16 = static_cast<std::int16_t>(static_cast<std::uint16_t>(static_cast<std::uint32_t>(tenths) & 0xFFFFu));
  return as16 < 0 ? 0u : static_cast<std::uint16_t>(as16);
}

// Light sample: hipoteza Z-207 – the module ADC cannot exceed 1000 tenths, so the injected percent is clamped.
std::uint16_t sensor_light_sample(double percent)
{
  double p = percent;
  if (!(p > 0.0))
  {
    p = 0.0;
  }
  if (p > kLightMaxPercent)
  {
    p = kLightMaxPercent;
  }
  return static_cast<std::uint16_t>(clu_f2s32(static_cast<float>(p) * 10.0f));
}

// One 100 ms module tick: sample while the accumulator is within the period, else average and decide the report.
SensorModuleTick sensor_module_tick(SensorModuleState &m, std::uint16_t sample, std::uint32_t sensitivity,
                                    std::uint32_t threshold)
{
  SensorModuleTick out;
  const std::uint32_t period_ms = ((sensitivity / 100u) & 0xFFu) * kSensorTimerStepMs;
  if (m.acc_ms <= period_ms)
  {
    m.sum += sample;
    m.count = static_cast<std::uint16_t>(m.count + 1u);
    m.acc_ms += kSensorTimerStepMs;
    return out;
  }
  const auto average = static_cast<std::uint16_t>(m.count == 0u ? 0u : m.sum / m.count);
  m.acc_ms = 0;
  m.sum = 0;
  m.count = 0;
  const int delta = static_cast<int>(average) - static_cast<int>(m.last_reported);
  const auto magnitude = static_cast<std::uint32_t>(delta < 0 ? -delta : delta);
  if (magnitude >= static_cast<std::uint16_t>(threshold))
  {
    m.last_reported = average;
    out.report = true;
    out.value = average;
  }
  return out;
}

} // namespace smartpanel
