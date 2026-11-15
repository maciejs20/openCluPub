#pragma once

// PCF857x expander plugin (docs/clu-plugins.md 14): the I2C expanders of the board spec (one built-in instance per
// BoardDevice, not removable) and the operator expanders pcf1..pcf8 of /plugins/pcf<n>.json on the board I2C bus or
// an own bus of /plugins/i2c.json (own_i2c.h).  Channels are bound to IO_MODULE_DIN_8 ports like ESP32 pins
// ("pcf1/p0", "din/di1"): inputs are read on the pin sample passes of the cluplug task (INT-gated reads, every
// cfg::kPinSampleMs) and run the module Inertion filter; outputs follow the DOUT ports with the output policy of the
// ESP32 plugin (off at start, kept over a Lua unload, every DOUT write applied).  Built only with the i2c_expander
// feature: callers outside the plugins module use plugins/plugins.h inside if constexpr (docs/architektura.md G3).
// Internal header of the plugins module.
//
// Threads: init(), poll() and owns_target() only from the cluplug task.  The public views of plugins.h are copies
// under a mutex.

#include <cstdint>

namespace plugins::pcf857x
{

// Starts the board device instances, the own I2C buses and the operator expanders of
// the saved bus files (outputs off, inputs high).  cluplug task, once, after the ESP32 plugin's init().
void init();

// One loop: applies a new bus configuration (changed or removed expanders: outputs off, then stop), runs a requested
// own bus scan, follows the Lua state and the port snapshot of the ESP32 plugin (bindings, outputs), on a pin sample
// pass (`pin_sample`) reads the input ports and feeds them through the module filter to the DINs, retries a chip that
// does not answer and publishes the view.  cluplug task, after the ESP32 plugin's poll().
void poll(uint32_t now_ms, bool lua_loaded, uint32_t lua_loads, bool pin_sample);

// True when the plugin part of `target` is an instance of this plugin (its bindings are checked here, not by the
// ESP32 plugin).  cluplug task.
bool owns_target(const char *target);

} // namespace plugins::pcf857x
