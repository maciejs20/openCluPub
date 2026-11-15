#pragma once

// Output channel policy of the ESP32 plugin: what level a digital output channel gets at each event, like an
// output of IO_MODULE_DIN_8 (docs/clu-plugins.md 4.6, operator decision 2026-10-14).  The module starts with all
// outputs off and keeps them when the CLU disappears or restarts (docs/module-firmware/reference/io-module-din-8.md
// 4.1, 4.2); the CLU writes every DOUT Value set to the module (SETOUT / CLROUT on every set,
// docs/non-free/clu-firmware/code/topics/objects-io-automation.c lDoutClass_Value), so a reloaded project's
// OnInit decides.
// The plugin (src/plugins/esp32) only applies the action this file returns.
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <cstdint>

#include "esp32_config.h"

namespace plugins
{

// Event an output channel reacts to.
enum class OutputEvent : uint8_t
{
  PowerUp,      // plugin start after power-up or any ESP32 restart (watchdog, OTA, settings, killme), deep sleep wake
  LuaUnload,    // Lua reload, req_reset, project upload, Grenton stop, CLU loss: Lua is no longer loaded
  LuaNotLoaded, // a poll while Lua is not loaded
  ConfigChange, // a new channel configuration was applied
  LuaApply,     // Lua is loaded and a DOUT write or a port list change reached the plugin
};

// What the event needs to know.
struct OutputInput
{
  OutputEvent event = OutputEvent::PowerUp;
  bool held = false;           // PowerUp: the channel was held over deep sleep with a valid record
  bool held_level = false;     // PowerUp: the held level
  bool config_changed = false; // ConfigChange: mode, invert, pin or pin owner of this channel changed
  bool port_seen = false;      // LuaApply: a DOUT port names this channel
  int32_t port_value = 0;      // LuaApply: the DOUT Value of that port
};

// Action: drive `level` (logical; off = false), or keep the current level when `drive` is false.
struct OutputAction
{
  bool drive = false;
  bool level = false;
};

// Decides the action of one output channel.  PowerUp: off, or the held level after deep sleep.  LuaUnload and
// LuaNotLoaded: keep.  ConfigChange: off when this channel changed, else keep.  LuaApply: the port value, off for a
// channel no port drives; applied on every write, also an equal one.
OutputAction output_action(const OutputInput &in);

// True when the output-relevant configuration of a channel changed: availability (pin owner), mode, invert or pin.
bool output_config_changed(const Esp32Channel &old_ch, bool old_available, const Esp32Channel &new_ch,
                           bool new_available);

// True when anything of a channel's configuration that the input path uses changed: availability, pin or any
// field (mode, invert, pull-up, debounce, thresholds, value, scale).  An unchanged channel keeps its run-time
// state (debounce, edge merge, module filter, binding) when another channel is reconfigured.
bool channel_config_changed(const Esp32Channel &old_ch, bool old_available, const Esp32Channel &new_ch,
                            bool new_available);

} // namespace plugins
