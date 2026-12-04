#pragma once

// Decisions of the run-time radio options (2.0.0, src/net/radio_options.cpp): Wi-Fi roaming with 802.11r fast
// transition (setting wifi_roaming, Z-1023) and automatic light sleep (setting light_sleep, Z-1018).  The firmware
// reads the settings, calls the platform switches and logs; these functions decide.  No hardware, no logging; any
// thread, no shared state.

#include <cstdint>

namespace power_radio
{

// What the firmware logs after applying roaming.
enum class RoamingNote : std::uint8_t
{
  Off,     // roaming off
  On,      // roaming on, 802.11r where the access points offer it
  Refused, // roaming wanted, the platform refused it
};

// Result of applying wifi_roaming.
struct RoamingPlan
{
  bool fast_transition = false; // the value for net::set_fast_transition()
  RoamingNote note = RoamingNote::Off;
};

// 802.11r is on only when roaming is wanted and the platform accepted it (`accepted`, the net::set_roaming() result).
RoamingPlan plan_roaming(bool wanted, bool accepted);

// Whether cpu_clock::set_light_sleep() is called: only when the setting differs from the platform state.
bool light_sleep_needs_switch(bool wanted, bool current);

// Whether light sleep counts as refused (power.light_sleep_refused): wanted and the switch failed.  With no switch
// needed (`switched` false) it is never refused.
bool light_sleep_refused(bool wanted, bool switched, bool switch_ok);

} // namespace power_radio
