// Purpose: the PIDcontroller model of CLU 5.15.24 (see pid_core.h), written from the behaviour of lPidClass_Source,
// lPidClass_SwitchTime, lPidClass_Kaczm, lPidClass_PID, Init and on_timer (build/spec-virtual-classes.md section 3).

#include "pid/pid_core.h"

#include "clu_number.h"

#include <cmath>

namespace clu_objects::pid
{
namespace
{

using grenton::runtime::clu_d2iz;
using grenton::runtime::clu_d2uiz;

// Stage-1 measurements before the step response starts, the TIMEPOS that starts it anyway (60 s) and the stage-2
// sample count needed for the end test.
constexpr std::uint16_t kStage1Samples = 4;
constexpr std::uint32_t kStage1Timeout = 600;
constexpr std::uint16_t kStage2Samples = 20;
// Limits of the identified switch times (0.1 s) and of the duty cycle (per mille).
constexpr std::uint32_t kMinSwitch = 20;
constexpr std::uint32_t kMaxSwitch = 3000;
constexpr std::uint32_t kLongStep = 6000;
constexpr std::int32_t kDutyMax = 1000;
// Control value ranges: Kaczmarz output, PID anti-windup window and output.
constexpr std::int32_t kKaczmarzMax = 11000;
constexpr int kWindupLow = -2000;
constexpr int kWindupHigh = 12000;
constexpr std::int32_t kPidMax = 10000;
// TIMEPOS wraps here (0xFFFFFFFE).
constexpr std::uint32_t kTimeposWrap = 0xFFFFFFFEu;

// Sets the state bits of FLAGS.
void set_state(Pid &p, std::uint8_t state)
{
  p.flags = static_cast<std::uint8_t>((p.flags & 0xF0u) | (state & 0x0Fu));
}

// First sample of a stage: base, min and max are the sample, ds is huge, y_1 the last y.
void stage_init(Pid &p, float f)
{
  if (p.count_s == 0)
  {
    p.base_s = f;
    p.max_s = f;
    p.min_s = f;
    p.ds = 1e12f;
    p.y_1 = p.y;
  }
}

// Smallest non-zero step between samples.
void track_step(Pid &p, float f)
{
  const float d = std::fabs(f - p.y_1);
  if (d > 0.0f && d < p.ds)
  {
    p.ds = d;
  }
}

// Stage 1 (idle measurement): four samples give the noise level and start the step response.
void source_stage1(Pid &p, float f, Events &out)
{
  stage_init(p, f);
  p.y = f;
  p.max_s = f > p.max_s ? f : p.max_s;
  p.min_s = f < p.min_s ? f : p.min_s;
  track_step(p, f);
  p.count_s = static_cast<std::uint16_t>(p.count_s + 1);
  if (p.count_s == kStage1Samples)
  {
    p.noise_lvl = p.max_s - p.min_s;
    p.modelling = 2;
    p.outvalue = 1;
    out.add(kEvChange);
    out.add(kEvOutOn);
    p.stage2_start = p.timepos;
    p.base_s = p.y;
  }
  p.y_1 = p.y;
}

// End of stage 2: the switch-time limits from the sample interval and the step duration, then control (stage 0).
void finish_stage2(Pid &p)
{
  const std::uint32_t avg = p.intrv_sum / p.intrv_c;
  p.min_st = avg < kMinSwitch + 1 ? kMinSwitch : avg;
  const std::uint32_t dt = p.timepos - p.stage2_start;
  if (dt <= kLongStep)
  {
    p.max_st = (dt >> 1) <= kMinSwitch ? kMaxSwitch : dt >> 1;
    p.switchtime = (p.min_st + p.max_st) >> 1;
  }
  else
  {
    p.max_st = kMaxSwitch;
    const std::uint32_t mid = (p.min_st + p.max_st) >> 1;
    p.switchtime = mid < kMaxSwitch ? mid : kMaxSwitch;
  }
  p.modelling = 0;
  p.timepos = 0;
  p.y_1 = p.base_s;
  p.skaler = 10000.0f / p.base_s;
  p.count_s = 1;
}

// Stage 2 (step response): the sample interval statistics and the end test base + 10 * ds.
void source_stage2(Pid &p, float f)
{
  stage_init(p, f);
  p.y = f;
  p.intrv_sum += p.timepos - p.last_update;
  p.intrv_c = static_cast<std::uint16_t>(p.intrv_c + 1);
  track_step(p, f);
  p.count_s = static_cast<std::uint16_t>(p.count_s + 1);
  p.y_1 = p.y;
  if (p.intrv_c > kStage2Samples && p.ds > 0.0f && p.y > p.base_s + 10.0f * p.ds)
  {
    finish_stage2(p);
  }
}

// One switching period of control (stage 0): the averaged measurement, the controller step and the new duty cycle.
void control_period(Pid &p)
{
  p.y = p.count_s == 0 ? p.y_1 : p.y / static_cast<float>(p.count_s);
  p.count_s = 0;
  const std::uint8_t mode = mode_of(p);
  if (mode == kModeKaczmarz && !kaczmarz(p))
  {
    set_state(p, kStopped);
  }
  else if (mode == kModePid)
  {
    pid_step(p);
  }
  p.dutycycle = p.u / 10;
  if (p.dutycycle > kDutyMax)
  {
    p.dutycycle = kDutyMax;
  }
  p.y = 0.0f;
}

// Output of stage 0 inside the switching period: on for DUTYCYCLE per mille of it.
void control_output(Pid &p, Events &out)
{
  const std::uint32_t phase = p.timepos % p.switchtime;
  const bool on = phase < static_cast<std::uint32_t>(p.dutycycle) * p.switchtime / 1000u;
  if (on && p.outvalue == 0)
  {
    p.outvalue = 1;
    out.add(kEvChange);
    out.add(kEvOutOn);
    out.add(kEvInternal);
  }
  else if (!on && p.outvalue == 1)
  {
    p.outvalue = 0;
    out.add(kEvChange);
    out.add(kEvOutOff);
    out.add(kEvInternal);
  }
  else if (!on)
  {
    p.outvalue = 0;
  }
}

} // namespace

// FLAGS state bits.
std::uint8_t state_of(const Pid &p)
{
  return static_cast<std::uint8_t>(p.flags & 0x0Fu);
}

// FLAGS mode bits.
std::uint8_t mode_of(const Pid &p)
{
  return static_cast<std::uint8_t>((p.flags >> 4) & 0x0Fu);
}

// lPidClass_Source (N:120329): only while not STOPPED; LAST_UPDATE follows TIMEPOS in every stage.
void source(Pid &p, double v, Events &out)
{
  if (state_of(p) == kStopped)
  {
    return;
  }
  const auto f = static_cast<float>(v);
  if (p.modelling == 1)
  {
    source_stage1(p, f, out);
  }
  else if (p.modelling == 2)
  {
    source_stage2(p, f);
  }
  else if (p.modelling == 0)
  {
    p.y += f;
    p.count_s = static_cast<std::uint16_t>(p.count_s + 1);
  }
  p.last_update = p.timepos;
}

// Start method.
void start(Pid &p, Events &out)
{
  set_state(p, kRunning);
  out.add(kEvStart);
  out.add(kEvInternal);
}

// Stop method.
void stop(Pid &p, Events &out)
{
  set_state(p, kStopped);
  out.add(kEvStop);
  p.outvalue = 0;
  out.add(kEvOutOff);
  out.add(kEvInternal);
  p.modelling = 1;
}

// Pause method (method 3 of the Lua table, not in the XML).
void pause(Pid &p, Events &out)
{
  set_state(p, kStopped);
  p.outvalue = 0;
  out.add(kEvOutOff);
  out.add(kEvInternal);
}

// on_timer (img 0xa3e6c), every 100 ms while RUNNING; TIMEPOS counts every step.
void timer_step(Pid &p, Events &out)
{
  if (state_of(p) != kRunning)
  {
    return;
  }
  if (p.modelling == 1)
  {
    p.outvalue = 0;
    if (p.timepos >= kStage1Timeout)
    {
      p.outvalue = 1;
      p.stage2_start = p.timepos;
      out.add(kEvChange);
      out.add(kEvOutOn);
      out.add(kEvInternal);
      p.base_s = p.y;
      p.modelling = 2;
    }
  }
  else if (p.modelling == 2)
  {
    // The CLU raises OnChange while the output stays 0 during the step response.
    if (p.outvalue == 0)
    {
      out.add(kEvChange);
      out.add(kEvInternal);
    }
  }
  else if (p.modelling == 0)
  {
    if (p.timepos % p.switchtime == 0)
    {
      control_period(p);
    }
    control_output(p, out);
  }
  p.timepos += 1;
  if (p.timepos >= kTimeposWrap)
  {
    p.timepos = 0;
    p.last_update = 0;
  }
}

// Refusal code of a Kp / Ki / Kd set before its argument is read (lPidClass_Kp/Ki/Kd ann:129717-129803: the mode
// check comes before luaL_checknumber): 201 outside PID mode, else 0.
int gain_refusal(const Pid &p)
{
  return mode_of(p) != kModePid ? kCodeWrongMode : 0;
}

// Refusal code of an A / B set before its argument is read (lPidClass_KaczA/KaczB ann:129872-129935): 201 outside
// Kaczmarz mode, 202 before the identification started, else 0.
int model_refusal(const Pid &p)
{
  if (mode_of(p) != kModeKaczmarz)
  {
    return kCodeWrongMode;
  }
  return p.modelling == 0 ? kCodeNotModelled : 0;
}

// Kp / Ki / Kd set: only in PID mode.
int set_gain(Pid &p, float &gain, double v, Events &out)
{
  const int refused = gain_refusal(p);
  if (refused != 0)
  {
    return refused;
  }
  gain = static_cast<float>(v);
  out.add(kEvInternal);
  return 0;
}

// SwitchTime set (lPidClass_SwitchTime N:120287): seconds x 10 as uint32, checked against the identified limits.
int set_switch_time(Pid &p, double v, Events &out)
{
  const std::uint32_t st = clu_d2uiz(v * 10.0);
  if (p.modelling == 1)
  {
    return kCodeModelling;
  }
  if (st < p.min_st)
  {
    return kCodeBelowMin;
  }
  if (st > p.max_st)
  {
    return kCodeAboveMax;
  }
  if (mode_of(p) == kModeKaczmarz)
  {
    return kCodeWrongMode;
  }
  p.switchtime = st;
  out.add(kEvInternal);
  return 0;
}

// A / B set: only in Kaczmarz mode and after the identification started.
int set_model(Pid &p, float &coefficient, double v, Events &out)
{
  const int refused = model_refusal(p);
  if (refused != 0)
  {
    return refused;
  }
  coefficient = static_cast<float>(v);
  out.add(kEvInternal);
  return 0;
}

// Mode set: ((uint32)v << 4) & 0xF0 replaces the mode bits (any 0..15); the conversion is __aeabi_d2uiz (5.13.02
// lPidClass_Mode dump 302792-302810, asm 0xa4a7e), so a negative mode is 0.  The 5.15.24 body is not in its export.
void set_mode(Pid &p, double v, Events &out)
{
  const std::uint32_t m = clu_d2uiz(v);
  const auto bits = static_cast<std::uint8_t>((m << 4) & 0xF0u);
  p.flags = static_cast<std::uint8_t>((p.flags & 0x0Fu) | bits);
  out.add(kEvInternal);
}

// Kaczmarz estimate and control value in single precision.
bool kaczmarz(Pid &p)
{
  const float sk = p.skaler;
  if (p.autotune)
  {
    const float uf = static_cast<float>(p.u);
    const float n = p.y * sk - (p.y_1 * sk * p.a + uf * p.b);
    const float m = p.alpha + p.y_1 * p.y_1 * sk * sk + static_cast<float>(p.u * p.u);
    if (m == 0.0f)
    {
      return false;
    }
    p.a += p.gamma * p.y_1 * sk * n / m;
    p.b += uf * p.gamma * n / m;
    if (!(p.b > 0.0f) || p.r == p.a * p.y)
    {
      return false;
    }
  }
  const float raw = (1.0f / p.b) * (p.r * sk - p.a * p.y * sk);
  std::int32_t nu = clu_d2iz(static_cast<double>(raw));
  nu = nu > kKaczmarzMax ? kKaczmarzMax : (nu < 0 ? 0 : nu);
  p.u = nu;
  p.y_1 = p.y;
  return true;
}

// PID step: the integral takes the old error inside the anti-windup window (like the CLU), output 0..10000.  The
// x10000 product is single precision like the CLU (lPidClass_PID dump 0xa443c-0xa4460: VMUL.F32, then
// VCVT.S32.F32); the float result converts exactly to double, so clu_d2iz truncates the same value.  The native test
// values assume no fused multiply-add (x86-64 without FMA, no contraction).
void pid_step(Pid &p)
{
  const float e1 = p.err;
  p.err = p.r - p.y;
  const float sum = p.kp * p.err + p.ki * p.i_err + p.kd * (p.err - e1);
  const float scaled = sum * 10000.0f;
  const std::int32_t ret = clu_d2iz(static_cast<double>(scaled));
  if (ret >= kWindupLow && ret <= kWindupHigh)
  {
    p.i_err += e1;
  }
  p.u = ret < 0 ? 0 : (ret > kPidMax ? kPidMax : ret);
}

} // namespace clu_objects::pid
