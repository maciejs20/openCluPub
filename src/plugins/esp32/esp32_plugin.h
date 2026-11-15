#pragma once

// ESP32 built-in plugin: the free GPIO of the board as channels (docs/clu-plugins.md 2, 4.1-4.3, 4.6).
// Built-in: always present; cannot be removed or duplicated.  The channels come from the board
// table (lib/plugins/plugins_model esp32_config): pins without a role and pins of board functions (free
// only in mode "gpio"), plus the backlight channel.  Modes and options come from /plugins/esp32.json
// (the host reads it); without the file every pin channel is off.
//
// Threads: init(), configure(), poll() and hold_for_sleep() only from the cluplug
// task.  channel_count(), channel_at() and binding_issue_at() from any task: they read a copy
// published under a mutex with a bounded wait.

#include "board_config.h"
#include "plugins/plugins.h"
#include "esp32_config.h"
#include "grenton/grenton.h"

#include <cstddef>
#include <cstdint>

namespace plugins
{

class EspPlugin
{
public:
  // Creates the mutex of the published view and the fixed channel list of the board.
  EspPlugin();

  // Takes the board function modes `board` and the configuration `config`, decides which channels may
  // use their pin (check_pin_alloc with the active modes) and sets the pins up.  Outputs start
  // off (like IO_MODULE_DIN_8 at power-up), except after a wake-up from deep sleep: then an output that was held keeps
  // the level it had and the hold is released only after the pin drives that level again (4.6).
  // Called once from the cluplug task, before the first poll().
  void init(const board_model::BoardConfig &board, const Esp32Config &config);

  // Applies a new configuration (saved from the web page): an output whose mode, invert, pin or
  // pin owner changed goes off, the others keep their level; pins whose mode changed are reset and set up again;
  // outputs follow Lua again in the next poll.
  void configure(const Esp32Config &config);

  // One loop: refreshes the output snapshot when its seq changed, drives the outputs (only while Lua is loaded, on
  // every DOUT write; otherwise the levels are kept), reads the input pins when `pin_sample` (the pass of the pin
  // sample clock, every cfg::kPinSampleMs: debounce or threshold; a channel bound to a module DIN through the module
  // filter; edge merge, grenton::post_port_input()), offers kept edges again on the other passes and publishes the
  // view.  `lua_loaded` and `lua_loads` (successful loads since start) come from grenton::status().
  void poll(uint32_t now_ms, bool lua_loaded, uint32_t lua_loads, bool pin_sample);

  // Before deep sleep: keeps the current output levels (decision 2026-10-09),
  // records them in RTC memory and enables the pad hold.  The backlight channel is not held.
  void hold_for_sleep();

  // Number of channels (pin channels + backlight).  Any task.
  size_t channel_count() const;

  // Number of pin channels only (backlight not counted; 0 while the plugin is off).  Any task.
  size_t pin_channel_count() const;

  // View of the channel at `index`.  Any task.  False when out of range or the view is busy for
  // longer than cfg::kCluPlugViewLockWaitMs.
  bool channel_at(size_t index, ChannelView &out) const;

  // Copy of the port-outputs snapshot this plugin keeps (nullptr without memory) and `generation`, which changes with
  // every copy (every DOUT write, also an equal one, and every port list change).  cluplug task only: the PCF857x
  // plugin reads it after poll().  `targets` = binding sequence of the copy (plugins::copy_targets_seq, Z-863 A4-04).
  const grenton::PortOutputsSnapshot *outputs_snapshot(uint32_t &generation, uint32_t &targets) const;

  // Number of port bindings with an irregularity found in the last snapshot.  Any task.
  size_t binding_issue_count() const;

  // Binding irregularity `index` (0..binding_issue_count()-1, at most cfg::kCluPlugIssueMax kept).
  // Any task.  False when out of range or the view is busy.
  bool binding_issue_at(size_t index, BindingIssueView &out) const;
};

} // namespace plugins
