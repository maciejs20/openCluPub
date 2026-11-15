#pragma once

// Purpose: the PIDcontroller (class 14) model of CLU 5.15.24 without Lua (lPidClass_* N:120115-120569, Init img
// 0xa3d98, timer img 0xa3e6c, accessors img 0xa3534-0xa3a9f): the device and item fields with the CLU defaults, the
// identification stages 1 and 2, the Kaczmarz and PID steps in single precision, the duty-cycle output of the 100 ms
// timer, Source, Start / Stop / Pause and the setters with their return codes.  Every operation lists the events it
// raises, in the CLU order, in an Events list the plugin turns into Lua events.
// Pure functions; the plugin (pid.cpp) calls them from the grenton task.

#include <cstdint>

namespace clu_objects::pid
{

// Event vectors: 0 OnChange (ControlOut changed), 1 OnStart, 2 OnStop, 4 OnOutOn, 5 OnOutOff, 6 internal change.
inline constexpr std::uint8_t kEvChange = 0;
inline constexpr std::uint8_t kEvStart = 1;
inline constexpr std::uint8_t kEvStop = 2;
inline constexpr std::uint8_t kEvOutOn = 4;
inline constexpr std::uint8_t kEvOutOff = 5;
inline constexpr std::uint8_t kEvInternal = 6;

// FLAGS: state bits 0..3 (0 STOPPED, 1 RUNNING), mode bits 4..7 (1 PID, 2 KACZMARZ).
inline constexpr std::uint8_t kStopped = 0;
inline constexpr std::uint8_t kRunning = 1;
inline constexpr std::uint8_t kModePid = 1;
inline constexpr std::uint8_t kModeKaczmarz = 2;

// Return codes of the setters.
inline constexpr int kCodeModelling = 100;
inline constexpr int kCodeBelowMin = 101;
inline constexpr int kCodeAboveMax = 102;
inline constexpr int kCodeWrongMode = 201;
inline constexpr int kCodeNotModelled = 202;

// Events raised by one operation, in order.
struct Events
{
  std::uint8_t n = 0;
  std::uint8_t ev[8] = {};

  // Appends event `e` (more than 8 cannot happen in one operation).
  void add(std::uint8_t e)
  {
    if (n < sizeof ev)
    {
      ev[n++] = e;
    }
  }
};

// Device (Create) and item (Init) fields of one controller with the CLU defaults.
struct Pid
{
  float r = 0.0f;
  float y = 0.0f;
  float y_1 = 0.0f;
  float err = 0.0f;
  float i_err = 0.0f;
  std::int32_t u = 20000;
  float kp = 0.3f;
  float ki = 0.03f;
  float kd = 0.1f;
  bool autotune = true;
  std::uint32_t min_st = 20;
  std::uint32_t max_st = 3000;
  float a = 0.9f;
  float b = 0.1f;
  float alpha = 0.01f;
  float gamma = 0.2f;
  std::uint32_t intrv_sum = 0;
  std::uint16_t intrv_c = 0;
  float base_s = 0.0f;
  float min_s = 0.0f;
  float max_s = 0.0f;
  float ds = 0.0f;
  float skaler = 1.0f;
  float noise_lvl = -1.0f;
  std::uint16_t count_s = 0;
  // Item fields (0.1 s units for the times, per mille for the duty cycle).
  std::int32_t dutycycle = 500;
  std::uint32_t switchtime = 600;
  std::uint32_t timepos = 0;
  std::uint32_t last_update = 0;
  std::uint32_t stage2_start = 0;
  std::uint8_t modelling = 1;
  std::uint8_t flags = 0x20;
  std::uint8_t outvalue = 0;
};

// State (FLAGS & 0x0F) and mode ((FLAGS >> 4) & 0x0F).
std::uint8_t state_of(const Pid &p);
std::uint8_t mode_of(const Pid &p);

// Method 0 Source(v): the measurement fed to the running stage (nothing while STOPPED).
void source(Pid &p, double v, Events &out);
// Method 1 Start: RUNNING, OnStart and the change vector (every call).
void start(Pid &p, Events &out);
// Method 2 Stop: STOPPED, OnStop, output 0 with OnOutOff and the change vector (every call), back to stage 1.
void stop(Pid &p, Events &out);
// Method 3 Pause (not in the XML): STOPPED, output 0 with OnOutOff and the change vector; the stage is kept.
void pause(Pid &p, Events &out);
// The 100 ms timer step (only while RUNNING).
void timer_step(Pid &p, Events &out);

// Codes the CLU answers before it reads the argument: Kp/Ki/Kd (201 outside PID mode) and A/B (201 outside
// Kaczmarz mode, 202 before identification); 0 when the set goes on to read its number.
int gain_refusal(const Pid &p);
int model_refusal(const Pid &p);

// Setters with their codes: 0 = stored (the change vector raised), otherwise the CLU code.
int set_gain(Pid &p, float &gain, double v, Events &out);
int set_switch_time(Pid &p, double v, Events &out);
int set_model(Pid &p, float &coefficient, double v, Events &out);
void set_mode(Pid &p, double v, Events &out);

// One Kaczmarz step (lPidClass_Kaczm N:120185); false on an error of the estimate (the timer stops the controller).
bool kaczmarz(Pid &p);
// One PID step (lPidClass_PID N:120157).
void pid_step(Pid &p);

} // namespace clu_objects::pid
