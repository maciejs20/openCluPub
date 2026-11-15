#pragma once

// Purpose: FanController of the Thermostat (class 18, structure at thermostat +0xB4 in CLU 5.15.24,
// N:147892-148440): fan speed 0..3 from the distance between the set point and the temperature, the manual
// speed of FanMode, and the three fan outputs (low, medium, high) it switches.  Instead of calling the fan
// callbacks it returns the calls in a FanCalls list; the Thermostat applies them to its fan bindings.
// Pure logic; one object per Thermostat; called from the grenton task only.
// Invariants: speed is 0..3; medium <= high after any setter; a fan call is made only for a present fan.

#include <cstdint>

namespace clu_objects::thermostat
{

// FanController states (+0x1d).
enum class FanState : std::uint8_t
{
  Auto = 0,
  Manual = 1,
  Off = 2,
};

// FanController of one Thermostat with the Construct defaults (FUN_000c6144).
struct FanController
{
  float target = 0.0f;
  float medium = 2.0f;
  // 0x4f800000 = 4294967296.0f.
  float high = 4294967296.0f;
  bool present[3] = {false, false, false};
  std::uint8_t next_speed = 0;
  std::uint8_t speed = 0;
  FanState state = FanState::Auto;
  FanState last_state = FanState::Auto;
  bool direction = true;
  float hyst = 0.0f;
};

// One fan callback call: fan 0..2 (low, medium, high), value 0/1 and the force flag of a resend.
struct FanCall
{
  std::uint8_t fan = 0;
  bool on = false;
  bool force = false;
};

// Calls collected by one operation (a speed change through a missing fan makes at most 3 + 3).
struct FanCalls
{
  static constexpr int kMax = 6;
  FanCall calls[kMax];
  int count = 0;
};

// MediumFanSpeedDelta (23) / HighFanSpeedDelta (24) / FanSpeedHysteresis (25) setters: negative values are
// ignored; medium above high raises high, high below medium lowers medium.
void fan_set_medium(FanController &fc, float d);
void fan_set_high(FanController &fc, float d);
void fan_set_hysteresis(FanController &fc, float d);
// Thermostat on/off: off keeps the state to come back to; on returns to it.
void fan_set_on_off(FanController &fc, bool on);
// FanMode set with m = value + 1: 0 OFF with speed 0, 1 AUTO, 2..4 MANUAL with the next speed of a present fan.
void fan_set_mode(FanController &fc, std::uint8_t mode, FanCalls &out);
// Marks fan 0..2 as present (its binding was set).
void fan_set_present(FanController &fc, int fan);
// Changes the speed to `s` (FUN_000c649c): 1 = nothing to do (already that speed); 0 otherwise; a missing fan
// falls back to the next lower speed (low missing: nothing).
int fan_process_speed(FanController &fc, std::uint8_t s, FanCalls &out);
// Update with temperature `temp` against `target` (FUN_000c65b4); returns the resend flag.
int fan_update(FanController &fc, float temp, FanCalls &out);
// Off-update (FUN_000c653c): MANUAL keeps its speed (0), otherwise speed 0 (returns 1 when already 0).
int fan_off_update(FanController &fc, FanCalls &out);
// Resend (FUN_000c6814): the outputs of the current speed with force.
void fan_resend(const FanController &fc, FanCalls &out);

} // namespace clu_objects::thermostat
