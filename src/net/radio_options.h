#pragma once

// openClu's run-time radio options (2.0.0): Wi-Fi roaming with 802.11r fast transition (setting wifi_roaming, Z-1023)
// and automatic light sleep (setting light_sleep, Z-1018), applied live from the settings through the platform
// switches net::set_roaming(), net::set_fast_transition() (contract section 17) and cpu_clock::set_light_sleep()
// (contract section 14).  A field group absent on the board (config_store::kFields) is never read or applied.
//
// Threads: init() and tick() app task only; light_sleep_refused() any task.

namespace radio_options
{

// Registers the settings listener (change group kChangedRadio) and applies the stored values at the next tick().
// App task, setup, once; a refused registration is recorded with config_store::note_listener_missing() (fault
// sys.listenerMissing), and the settings then apply only at the start.
void init();

// Applies the settings after a change of group kChangedRadio (and once after init()).  App loop.
void tick();

// True while the light sleep setting is on and the platform refused it (cpu_clock::set_light_sleep() false); shown in
// /api/status power.light_sleep_refused and as a note on the settings page.  Any task.
bool light_sleep_refused();

} // namespace radio_options
