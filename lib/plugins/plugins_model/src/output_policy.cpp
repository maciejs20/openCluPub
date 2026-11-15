// Output channel policy of the ESP32 plugin (see output_policy.h).  Part of lib/plugins/plugins_model; pure logic.

#include "output_policy.h"

#include <cstddef>

namespace plugins
{

// One decision per event; an unknown event keeps the level (nothing is written by itself).
OutputAction output_action(const OutputInput &in)
{
  OutputAction a;
  switch (in.event)
  {
  case OutputEvent::PowerUp:
    // Module power-up: all outputs off; a deep sleep hold keeps its level (decision 2026-10-09).
    a.drive = true;
    a.level = in.held && in.held_level;
    break;
  case OutputEvent::LuaUnload:
  case OutputEvent::LuaNotLoaded:
    // The module keeps its outputs when the CLU disappears or restarts (no fail-safe).
    break;
  case OutputEvent::ConfigChange:
    a.drive = in.config_changed;
    break;
  case OutputEvent::LuaApply:
    a.drive = true;
    a.level = in.port_seen && in.port_value != 0;
    break;
  }
  return a;
}

// Compares only the fields that change what the pin does; thresholds and input options do not touch an output.
bool output_config_changed(const Esp32Channel &old_ch, bool old_available, const Esp32Channel &new_ch,
                           bool new_available)
{
  return old_available != new_available || old_ch.gpio != new_ch.gpio || esp32_mode(old_ch) != esp32_mode(new_ch) ||
         old_ch.v[kEspFieldInvert] != new_ch.v[kEspFieldInvert];
}

// Every field counts: each option can change how the input is read or filtered.
bool channel_config_changed(const Esp32Channel &old_ch, bool old_available, const Esp32Channel &new_ch,
                            bool new_available)
{
  if (old_available != new_available || old_ch.gpio != new_ch.gpio)
  {
    return true;
  }
  for (std::size_t f = 0; f < kEspFieldCount; ++f)
  {
    if (old_ch.v[f] != new_ch.v[f])
    {
      return true;
    }
  }
  return false;
}

} // namespace plugins
