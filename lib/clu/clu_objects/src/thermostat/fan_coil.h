#pragma once

// Purpose: FanCoil state machine of the Thermostat (class 18, structure at thermostat +0x90 in CLU 5.15.24,
// N:148480-149470): it gates the thermostat output by mode OFF (0), AUTO (1) or ON (2..4), with the delay
// timers T4, T8 and T12 fed by ControlSwitchDelay (lead), ProtectionDelayOn and ProtectionDelayOff.  States and
// timer offsets are transcribed from the 5.15.24 code, not from the 5.13.02 names (hypothesis H-13).
// Pure logic (no Lua, no clock): the Thermostat passes the elapsed milliseconds to kick().  One object per
// Thermostat; called from the grenton task only.
// Invariants: mode is 0..4; timers only count down (saturating at 0).

#include <cstdint>

namespace clu_objects::thermostat
{

// FanCoil of one Thermostat; all fields 0 after construction (Construct N:149497).
struct FanCoil
{
  std::uint8_t state = 0;
  std::uint8_t next = 0;
  std::uint32_t t4 = 0;
  std::uint32_t t8 = 0;
  std::uint32_t t12 = 0;
  // ControlSwitchDelay, ProtectionDelayOn, ProtectionDelayOff in ms (features 19, 20, 21).
  std::uint32_t lead = 0;
  std::uint32_t protect_on = 0;
  std::uint32_t protect_off = 0;
  std::uint8_t mode = 0;
  // Thermostat on/off as the FanCoil sees it (+0x1d).
  bool value = false;
  bool first_kick_done = false;
  std::uint32_t last_tick = 0;
};

// FanMode set with m = (uint8)(uint32)value + 1: 0 OFF (state 0), 1 AUTO and 2..4 ON (timers reset, state set);
// above 4 ignored (N:149173).
void fan_coil_set_mode(FanCoil &coil, std::uint8_t mode);
// Control-on / control-off of the thermostat output; nothing while the thermostat is off (value false).
void fan_coil_control_on(FanCoil &coil);
void fan_coil_control_off(FanCoil &coil);
// True when the output may go to a non-zero value / to zero now.
bool fan_coil_may_be_on(const FanCoil &coil);
bool fan_coil_may_be_off(const FanCoil &coil);
// True when the fans should run (FanController update instead of off-update).
bool fan_coil_fan_wanted(const FanCoil &coil);
// Thermostat on/off: on a change the mode reacts first, then `value` takes `on`.
void fan_coil_set_on_off(FanCoil &coil, bool on);
// Kick from the poll with the host millisecond clock `now_ms`: the elapsed time is now_ms - last_tick (the first
// kick measures from 0, i.e. from boot).
void fan_coil_kick(FanCoil &coil, std::uint32_t now_ms);

} // namespace clu_objects::thermostat
