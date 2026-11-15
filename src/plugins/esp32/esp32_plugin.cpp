// ESP32 built-in plugin: the free GPIO of the board as channels (docs/clu-plugins.md 2, 4.1-4.3, 4.6).
// The channel list (ids, pins, connectors) is fixed by the board table and built once in the
// constructor; the modes and options come from the configuration (lib/plugins/plugins_model esp32_config)
// and may change at run time through configure(); a save keeps the run-time state of every channel whose
// configuration did not change (an input at 1 is not reported again).  Which channels may use their pin is decided by
// check_pin_alloc() with the active board function modes: a pin of a board function only in mode
// "gpio".  An unavailable or "off" channel is not driven, not read and shown as disabled.
//
// Input direction: din: debounce (with inversion; default 0 = pass-through) -> edge merge -> deliver_input() ->
//   grenton::post_port_input(); ain: raw ADC -> threshold with hysteresis -> the same path.  The
//   module input is the DIN port whose `target` names "esp32/<channel>".  ain with "value" (voltage channel): every
//   101 ms (the ANALOG_DIN grid, adc_value.h) one analogRead(), the ESP-IDF calibration (adc_cal.h), the terminal
//   voltage and the module's 10-bit grid and calibration of the bound AnalogIN (ANALOG_DIN ain0..ain5) ->
//   grenton::post_port_value() after every sample (the module reports after every sample; a refused post is
//   offered again with the newest value).  An event that cannot be
//   queued stays in the channel's merge state and is offered again in the next loop.  A channel bound to a DIN
//   of IO_MODULE_DIN_8 or DIGITAL_INPUT_MINI_FM is read on the pin sample passes like every input (cfg::kPinSampleMs =
//   10 ms, operator 2026-10-20, Z-770) and runs the module Inertion filter (plugins_model din_channel_filter.h) with
//   the byte the CLU sent (snapshot `inertia`); every change of the filter output goes to the DIN, and after a Lua load
//   the current output is offered once (the CLU start asks every module for its inputs, S2); a Lua unload resets the
//   filter to the module's power-up state (CLU restart resets the modules, A-1).
// Output direction: whenever port_outputs_seq() changes (every DOUT Value write, also an equal one, and every port
//   list change) the snapshot is copied; while Lua is loaded each output channel drives the value of the DOUT port
//   that names it, off when no port names it.  The levels follow IO_MODULE_DIN_8 (lib/plugins/plugins_model
//   output_policy.h, 4.6): off at the start, kept while Lua is not loaded (reload, Grenton stop), off for a channel
//   whose configuration changed.  The backlight channel turns its DOUT value into
//   a power request; a bound backlight output owns the screen (decision 2026-10-10, lib/power/power_policy).
//   On a board without the backlight_channel feature or without a display (kHasBacklight == false) the
//   backlight channel is absent;
//   a binding saved from a panel image is silently ignored with one log line (Z-36).
// Deep sleep: hold_for_sleep() keeps the current output levels in RTC memory and the pad hold; after
//   the wake-up init() drives the same level, then releases the hold, and the outputs keep it until
//   Lua writes them.
//
// Thread safety: s_w->rt, s_w->cfg, s_outputs_snap and the merge state belong to the cluplug task.  Other
//   tasks read channel_at() / binding_issue_at(), which copy s_w->view under s_view_mu (bounded wait).
//   s_fixed is written once in the constructor and read-only afterwards.

#include "plugins/esp32/esp32_plugin.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_attr.h>
#include <esp_sleep.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>

#include "adc_value.h"
#include "app/app_config.h"
#include "board_types.h"
#include "bsp/board.h"
#include "channel_binding.h"
#include "plugins/plugins.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "debounce.h"
#include "din_channel_filter.h"
#include "edge_merge.h"
#include "output_policy.h"
#include "pin_clock.h"
#include "plugins/esp32/adc_cal.h"
#include "plugins/host/port_lookup.h"
#include "plugins/pcf857x/pcf857x_plugin.h"
#include "grenton/grenton.h"
#include "grenton_devices.h"
#include "modbus_config.h"
#include "resource_alloc.h"
#include "power/power_manager.h"
#include "power_policy.h"
#include "threshold.h"
#include "ui_display_state.h"

namespace plugins
{
namespace
{

namespace devices = grenton::devices;

constexpr const char *kTag = "esp32_plugin";

// Logs a failed GPIO driver call `what` on `gpio` with the IDF error name; returns true when it succeeded.  The pin
// stays as the driver left it (the channel shows its last state).  Caller's task.
bool check_gpio(esp_err_t err, const char *what, int gpio)
{
  if (err != ESP_OK)
  {
    LOGW(kTag, "%s(GPIO%d) failed: %s", what, gpio, esp_err_to_name(err));
    return false;
  }
  return true;
}
// Analog inputs (threshold and voltage channels) exist only on a board with the adc_value feature; without it the ADC
// calibration (adc_cal.cpp) is left out of the build (scripts/build/features.py).
constexpr bool kAdc = board::kFeatures.adc_value;
// The channel table of plugins_model (ESP32_MODEL_CHANNEL_CAP of board.ini) is the board's pin channel count.
static_assert(kEsp32MaxChannels == board::kLimits.esp32_channels,
              "ESP32_MODEL_CHANNEL_CAP differs from esp32_channels");

// Channel id of the backlight (channel index s_fixed_count).
constexpr char kBacklightId[] = "backlight";

// Marker of a valid sleep record in RTC memory.
constexpr uint32_t kSleepMagic = 0xE5320A0Cu;

// Fixed part of a pin channel: from the board table, never changes after the constructor.
struct FixedChan
{
  uint8_t gpio;
  bool strapping;
  bool no_pull; // input-only pad without internal pull resistors (classic ESP32 GPIO34-39)
  const char *connector;
  char id[kEsp32ChannelIdMax + 1];
  char label[kEsp32ChannelIdMax + 1]; // "GPIO<n>"
};

// Run-time state of a pin channel (cluplug task only).
struct RunChan
{
  Esp32Mode mode = Esp32Mode::Off;
  bool available = false;     // pin allowed in this mode with the active board modes
  bool output_state = false;  // output: level on the pin
  bool has_lua = false;       // output: a DOUT port names the channel and Lua is loaded
  int32_t lua_value = 0;      // output: value from the snapshot
  DebounceState debounce;
  ThresholdState threshold;
  EdgeMergeState edge;
  int32_t value = 0;          // input: 0/1 (din) or raw ADC (ain)
  // Input bound to a module DIN with a module filter (`bound`): the DIN and the filter (on the pin sample grid).
  DinChannelFilter dinf;
  uint32_t bound_sn = 0;
  uint8_t bound_number = 0;
  bool bound = false;
  din_module_filter::FilterKind bound_kind = din_module_filter::FilterKind::Io8;
  // Value channel (ain with "value"): next sample time, the last voltage in 0.01 V and whether it still has to
  // reach the bound AnalogIN.
  bool value_mode = false;
  bool value_started = false;
  uint32_t next_value_ms = 0;
  bool has_volts = false;
  int32_t hundredths = 0;
  bool value_pending = false;
  bool adc_error = false; // the last reading had no calibration: nothing goes to the AnalogIN
  // Place of the port that names the channel in the snapshot copy (port_lookup, Z-771).
  PortHint port_hint;
};

// Published copy for other tasks (under s_view_mu).
struct View
{
  int32_t value[kEsp32MaxChannels + 1] = {};
  int32_t lua_value[kEsp32MaxChannels + 1] = {};
  uint8_t mode[kEsp32MaxChannels] = {};
  bool available[kEsp32MaxChannels] = {};
  bool has_lua[kEsp32MaxChannels + 1] = {};
  bool value_mode[kEsp32MaxChannels] = {};
  bool has_volts[kEsp32MaxChannels] = {};
  int32_t hundredths[kEsp32MaxChannels] = {};
  uint16_t scale_mv[kEsp32MaxChannels] = {};
  bool adc_error[kEsp32MaxChannels] = {};
  uint8_t issue_count = 0; // all issues found (the list keeps the first cfg::kCluPlugIssueMax)
  BindingIssueView issues[cfg::kCluPlugIssueMax] = {};
};

// Working state of the plugin, about 1.7 KB: allocated once in the constructor (PSRAM first,
// CLAUDE.md §4).  cfg, rt and issues belong to the cluplug task; view is guarded by s_view_mu.
struct Work
{
  Esp32Config cfg;                               // configuration in effect
  Esp32Config old_cfg;                           // configure(): the configuration before the change
  RunChan rt[kEsp32MaxChannels];                 // run-time state of the pin channels
  View view;                                     // published copy for other tasks
  BindingIssueView issues[cfg::kCluPlugIssueMax]; // binding issues collected for the next publish
};
Work *s_w = nullptr;

FixedChan s_fixed[kEsp32MaxChannels] = {};
uint8_t s_fixed_count = 0;   // 0 also when s_w could not be allocated: the plugin then has no pin channels

board_model::BoardConfig s_board; // board function modes in effect
// True when the board has the backlight channel (board::kFeatures.backlight_channel) and a display
// (board::kFeatures.display); false otherwise.  The backlight channel is offered and driven only when this is
// true (Z-36).  constexpr: without it the backlight owner and request code is not built (Z-803).
constexpr bool kHasBacklight =
    board::kFeatures.backlight_channel && ui_display_state::display_has_backlight(board::kFeatures.display);
power::BacklightChannel s_backlight;
int32_t s_backlight_value = 0;
bool s_backlight_has_lua = false;
// A module output names the backlight channel: it owns the screen (decision 2026-10-10).
bool s_backlight_bound = false;
// True after a "backlight binding ignored" warning has been logged on a no-display image.
bool s_backlight_ignored_logged = false;
// The last backlight owner change was refused by the power manager and waits for a retry.
bool s_backlight_owner_retry = false;

StaticSemaphore_t s_view_mu_buf;
SemaphoreHandle_t s_view_mu = nullptr;

// Number of binding issues found in the last check (cluplug task only).
uint8_t s_issue_count = 0;

// Last observed port_outputs_seq value; a value no seq has forces a copy on the first poll.
uint32_t s_last_outputs_seq = 0xFFFFFFFFu;
bool s_lua_loaded = false;
// Script loads seen (grenton Snapshot::lua_loads): a change is a reload, also one too fast to see lua_loaded false.
uint32_t s_lua_loads = 0;
// Outputs must be driven from the snapshot in the next poll (Lua just loaded, configuration changed).
bool s_force_apply = false;

// Copy of the port-outputs snapshot (about 32 KB), allocated once in init() (PSRAM first).
// nullptr = no memory: the plugin drives no outputs and finds no input targets.
grenton::PortOutputsSnapshot *s_outputs_snap = nullptr;
// Copies of the snapshot since start (the PCF857x plugin reads the same copy and acts on a change).
uint32_t s_snap_gen = 0;
// Binding sequence of the copy (plugins::copy_targets_seq); cluplug task only.
uint32_t s_snap_targets = plugins::kTargetsUnknown;
// Binding sequence (grenton::port_targets_seq) of the last binding check after a snapshot copy (Z-771): a copy after a
// DOUT value change keeps the bindings and is not checked again.  cluplug task only.
uint32_t s_checked_targets = 0xFFFFFFFFu;

// Output levels kept over deep sleep (bit = channel index), valid when s_sleep_magic matches.  Referenced only under
// `if constexpr (board::kFeatures.deep_sleep)`: on a board without deep sleep nothing names them and the compiler
// drops them with the code (internal linkage, Z-803, Z-933 U-02).
[[maybe_unused]] RTC_DATA_ATTR uint32_t s_sleep_magic;
[[maybe_unused]] RTC_DATA_ATTR uint16_t s_sleep_held;
[[maybe_unused]] RTC_DATA_ATTR uint16_t s_sleep_levels;

// Allocates the snapshot copy (psram::allocate: PSRAM first, internal RAM with a log entry).
// Returns nullptr when neither heap has the block.  Called from the cluplug task (init()).
grenton::PortOutputsSnapshot *allocate_outputs_snap()
{
  void *mem = psram::allocate(sizeof(grenton::PortOutputsSnapshot), "esp32 outputs snapshot", kTag);
  if (mem == nullptr)
  {
    LOGE(kTag, "outputs snapshot alloc failed (%u B): no outputs, no input targets",
         static_cast<unsigned>(sizeof(grenton::PortOutputsSnapshot)));
    return nullptr;
  }
  return new (mem) grenton::PortOutputsSnapshot{};
}

// True when channel `i` is driven or read (mode not "off" and pin available).
bool in_use(size_t i)
{
  return s_w->rt[i].available && s_w->rt[i].mode != Esp32Mode::Off;
}

// Option `field` of channel `i` in the configuration in effect.
int32_t opt(size_t i, Esp32Field field)
{
  return s_w->cfg.ch[i].v[field];
}

using port_lookup::DinTarget;

// Lua value of the DOUT port that names ESP32 channel `channel_id`.  False when no output port names it.
// `hint` (may be nullptr): the channel's PortHint.
bool output_value_for(const char *channel_id, int32_t &value, PortHint *hint = nullptr)
{
  return port_lookup::output_value(s_outputs_snap, kEsp32PluginId, channel_id, value, hint);
}

// Module input driven by ESP32 channel `channel_id` (port_lookup::find_din); `hint` the channel's PortHint.
bool find_din_for(const char *channel_id, DinTarget &target, PortHint *hint)
{
  return port_lookup::find_din(s_outputs_snap, kEsp32PluginId, channel_id, target, hint);
}

// Port whose target names ESP32 channel `channel_id` (port_lookup::find_port).
bool find_port(const char *channel_id, const devices::OutputModule *&mod, uint8_t &position)
{
  return port_lookup::find_port(s_outputs_snap, kEsp32PluginId, channel_id, mod, position);
}

// Drives output channel `i` to `level` on every call (an equal level is harmless; a level kept over a Lua reload is
// corrected by the first write).  Logs only a change.
void drive(size_t i, bool level)
{
  RunChan &ch = s_w->rt[i];
  const esp_err_t set = gpio_set_level(static_cast<gpio_num_t>(s_fixed[i].gpio), level ? 1 : 0);
  if (level != ch.output_state)
  {
    // Checked only on a change: the call repeats on every write and must not log in that loop.
    check_gpio(set, "gpio_set_level", s_fixed[i].gpio);
    ch.output_state = level;
    LOGT(kTag, "%s out -> %d", s_fixed[i].id, static_cast<int>(level));
  }
}

// Builds the channel list the binding check needs (pin channels in effect + backlight if present).
size_t channel_refs(ChannelRef *refs)
{
  size_t n = 0;
  for (size_t i = 0; i < s_fixed_count; ++i)
  {
    refs[n].id = s_fixed[i].id;
    refs[n].kind = esp32_channel_kind(s_w->rt[i].mode, s_w->rt[i].value_mode);
    refs[n].enabled = in_use(i);
    ++n;
  }
  if (kHasBacklight)
  {
    refs[n].id = kBacklightId;
    refs[n].kind = ChannelKind::DigitalOut;
    refs[n].enabled = true;
    ++n;
  }
  return n;
}

// Converts the port kind of the module list to the binding direction; numeric ports (value, value_out)
// are value ports, which no ESP32 channel serves.
PortDir dir_of(devices::PortKind kind)
{
  switch (kind)
  {
  case devices::PortKind::In: return PortDir::In;
  case devices::PortKind::Out: return PortDir::Out;
  case devices::PortKind::Value:
  case devices::PortKind::ValueOut:
    break;
  }
  return PortDir::Value;
}

// Pin channel index named by `target` ("esp32/<id>"), or -1.
int channel_of_target(const char *target)
{
  for (size_t i = 0; i < s_fixed_count; ++i)
  {
    if (target_names_channel(target, kEsp32PluginId, s_fixed[i].id))
    {
      return static_cast<int>(i);
    }
  }
  return -1;
}

// Irregularity of a kind-compatible binding of a value channel: only ANALOG_DIN ain0..ain5 and a range that fits
// (adc_value.h).  Other channels have none beyond check_binding().
BindingIssue value_binding_issue(const char *type, const char *port_id, const char *target, AinBindingRange &range)
{
  const int i = channel_of_target(target);
  if (i < 0 || !s_w->rt[i].value_mode)
  {
    return BindingIssue::None;
  }
  return adc_value_binding_issue(type, port_id, static_cast<uint32_t>(opt(static_cast<size_t>(i), kEspFieldScale)),
                                 range);
}

// True when `target` names an instance of the PCF857x plugin, which checks that binding itself (a build without the
// i2c_expander feature has no such plugin: docs/architektura.md G3).
bool expander_target(const char *target)
{
  if constexpr (board::kFeatures.i2c_expander)
  {
    return pcf857x::owns_target(target);
  }
  return false;
}

// Plugins whose bindings this plugin leaves to them; Modbus only where the board links it (otherwise a "modbus/"
// binding stays an unknown plugin here, as before).
constexpr const char *kOtherPlugins[] = {
    mqtt_model::kPluginId, onewire_model::kPluginId,
    board::kFeatures.rs485 && board::kFeatures.modbus ? modbus_model::kPluginId : nullptr};

// Checks every plugin binding of the snapshot copy and keeps the irregularities for the view.  The
// number of issues is counted in full; the list keeps the first cfg::kCluPlugIssueMax.  A newly found
// irregularity is logged when the count changes (not every loop).
void check_bindings()
{
  ChannelRef refs[kEsp32MaxChannels + 1];
  const size_t nref = channel_refs(refs);
  const uint8_t before = s_issue_count;
  s_issue_count = 0;
  if (s_outputs_snap == nullptr)
  {
    return;
  }
  for (uint8_t m = 0; m < s_outputs_snap->count; ++m)
  {
    const devices::OutputModule &mod = s_outputs_snap->modules[m];
    for (uint8_t p = 0; p < mod.port_count; ++p)
    {
      // A binding of the MQTT, 1-Wire, Modbus or PCF857x plugin is checked by that plugin (Z-863 A4-02).
      if (mod.target[p][0] == '\0' ||
          plugins::target_in_any_plugin(mod.target[p], kOtherPlugins, sizeof kOtherPlugins / sizeof kOtherPlugins[0]) ||
          expander_target(mod.target[p]))
      {
        continue;
      }
      devices::PortView port;
      if (!devices::port_at(mod.type, p, port))
      {
        continue;
      }
      BindingIssue issue = check_binding(mod.target[p], dir_of(port.kind), kEsp32PluginId, refs, nref);
      AinBindingRange range;
      if (issue == BindingIssue::None)
      {
        issue = value_binding_issue(mod.type, port.id, mod.target[p], range);
      }
      if (issue == BindingIssue::None)
      {
        continue;
      }
      if (s_issue_count < cfg::kCluPlugIssueMax)
      {
        BindingIssueView &v = s_w->issues[s_issue_count];
        v.sn = mod.sn;
        v.port = port.id;
        std::snprintf(v.target, sizeof v.target, "%s", mod.target[p]);
        v.issue = issue;
        v.port_v = range.port_v;
        v.channel_mv = static_cast<uint16_t>(range.channel_mv);
      }
      if (s_issue_count < UINT8_MAX)
      {
        ++s_issue_count;
      }
    }
  }
  if (s_issue_count != before)
  {
    LOGW(kTag, "port bindings with an irregularity: %u", static_cast<unsigned>(s_issue_count));
  }
}

// Hands the screen to a module output bound to the backlight channel, or gives it back when the
// binding is removed (decision 2026-10-10).  Called after every snapshot copy and, after a change the
// power manager refused (lock busy), on every cycle until it is applied; acts on a change.
// On a no-display image (kHasBacklight == false) the backlight channel is not offered: any saved
// binding is ignored; the first detection is logged once (Z-36); the owner change is not built there (Z-803).
void update_backlight_owner()
{
  int32_t value = 0;
  const bool bound = output_value_for(kBacklightId, value);
  if constexpr (!kHasBacklight)
  {
    if (bound && !s_backlight_ignored_logged)
    {
      LOGI(kTag, "backlight binding ignored: image has no backlight channel");
      s_backlight_ignored_logged = true;
    }
    if (!bound)
    {
      s_backlight_ignored_logged = false;
    }
    return;
  }
  if (bound == s_backlight_bound && !s_backlight_owner_retry)
  {
    return;
  }
  // A refused change (power lock busy) is offered again on every cycle until it is applied.
  s_backlight_owner_retry = !power_manager::set_backlight_external(bound);
  if (s_backlight_owner_retry)
  {
    return;
  }
  s_backlight_bound = bound;
  // A new owner applies its level at once; without one the channel falls back to the edge rule.
  s_backlight.synced = false;
}

// Drives the outputs and the backlight from the snapshot copy.  Called while Lua is loaded, after
// a copy or when s_force_apply is set.
void apply_outputs()
{
  for (size_t i = 0; i < s_fixed_count; ++i)
  {
    RunChan &ch = s_w->rt[i];
    if (!in_use(i) || ch.mode != Esp32Mode::Dout)
    {
      continue;
    }
    int32_t value = 0;
    ch.has_lua = output_value_for(s_fixed[i].id, value, &ch.port_hint);
    ch.lua_value = value;
    OutputInput in;
    in.event = OutputEvent::LuaApply;
    in.port_seen = ch.has_lua;
    in.port_value = value;
    drive(i, output_action(in).level);
  }

  // The backlight block only on a board with the channel (Z-803).
  if constexpr (kHasBacklight)
  {
    int32_t value = 0;
    s_backlight_has_lua = output_value_for(kBacklightId, value);
    const bool level = s_backlight_has_lua && value != 0;
    s_backlight_value = level ? 1 : 0;
    // A bound output owns the screen: its level is applied once after taking control, then on changes.
    switch (power::backlight_channel_update(s_backlight, level, s_backlight_bound))
    {
    case power::BacklightRequest::On:
      power_manager::request_backlight(true);
      break;
    case power::BacklightRequest::Off:
      power_manager::request_backlight(false);
      break;
    case power::BacklightRequest::None:
      break;
    }
  }
}

// One raw value of input channel `i` (din: pin level, ain: raw ADC) at `ms` through the debounce or the threshold.
// Returns true when the level changed; `level` is the level after it; the view value is updated.
bool to_level(size_t i, uint16_t raw, uint32_t ms, bool &level)
{
  RunChan &ch = s_w->rt[i];
  bool changed = false;
  if (ch.mode == Esp32Mode::Din)
  {
    changed = debounce_update(ch.debounce, raw != 0, ms, static_cast<uint32_t>(opt(i, kEspFieldDebounce)),
                              opt(i, kEspFieldInvert) != 0);
    level = ch.debounce.confirmed;
    ch.value = level ? 1 : 0;
    return changed;
  }
  ch.value = raw;
  changed = threshold_update(ch.threshold, ch.value, opt(i, kEspFieldLow), opt(i, kEspFieldHigh));
  level = ch.threshold.output;
  return changed;
}

// Keeps the binding of channel `i` up to date: a new DIN or module type resets the module filter to the power-up
// state on the pin sample grid, a channel has a module filter only while it is bound to a DIN with one, and the
// Inertion byte the CLU sent is applied once per send.
void update_binding(size_t i, bool bound, const DinTarget &target)
{
  RunChan &ch = s_w->rt[i];
  const bool filtered = bound && target.has_kind;
  if (filtered && (!ch.bound || ch.bound_sn != target.sn || ch.bound_number != target.number ||
                   ch.bound_kind != target.kind))
  {
    din_filter_bind(ch.dinf, target.kind, cfg::kPinSampleMs);
  }
  ch.bound = filtered;
  ch.bound_sn = filtered ? target.sn : 0u;
  ch.bound_number = filtered ? target.number : 0u;
  ch.bound_kind = target.kind;
  if (filtered && din_filter_inertia(ch.dinf, target.inertia, target.inertia_seq))
  {
    LOGD(kTag, "%s inertia byte %u, window %u", s_fixed[i].id, static_cast<unsigned>(target.inertia),
         static_cast<unsigned>(ch.dinf.filter.window()));
  }
}

// One pin sample of input channel `i` (pin sample pass): din through debounce, ain through the threshold; a channel
// with a module filter passes the level through it and offers each level the DIN has to get, the others offer a
// change; through the edge merge to the DIN port that names the channel, without one the edge is dropped.  Returns
// true when an edge was offered (or dropped).
bool sample_input(size_t i, uint32_t now_ms, bool bound, DinTarget &target)
{
  RunChan &ch = s_w->rt[i];
  uint16_t raw = static_cast<uint16_t>(gpio_get_level(static_cast<gpio_num_t>(s_fixed[i].gpio)) != 0);
  if constexpr (kAdc)
  {
    if (ch.mode == Esp32Mode::Ain)
    {
      raw = static_cast<uint16_t>(analogRead(s_fixed[i].gpio));
    }
  }
  bool level = false;
  const bool changed = to_level(i, raw, now_ms, level);
  if (!bound)
  {
    // No module input names the channel: the edge is dropped, nothing waits for a target.
    bool value = false;
    uint8_t edges = 0;
    edge_merge_take(ch.edge, value, edges);
    return true;
  }
  bool post_level = false;
  if (ch.bound && din_filter_sample(ch.dinf, level, post_level))
  {
    edge_submit(ch.edge, true, post_level, &port_lookup::post_edge, &target);
    return true;
  }
  if (!ch.bound && changed)
  {
    edge_submit(ch.edge, true, level, &port_lookup::post_edge, &target);
    return true;
  }
  return false;
}

// AnalogIN fed by value channel `channel_id`: module SN, port position and the input group.  False when no port
// names the channel or the port is not ANALOG_DIN ain0..ain5 (a binding issue, kind_mismatch).
bool find_ain_for(const char *channel_id, uint32_t &sn, uint8_t &position, AinGroup &group)
{
  const devices::OutputModule *mod = nullptr;
  uint8_t p = 0;
  devices::PortView port;
  if (!find_port(channel_id, mod, p) || !devices::port_at(mod->type, p, port))
  {
    return false;
  }
  const AinPort ain = ain_port(mod->type, port.id);
  if (!ain.bindable)
  {
    return false;
  }
  sn = mod->sn;
  position = p;
  group = ain_group(ain.ain);
  return true;
}

// Value channel `i`: on the 101 ms grid one raw read and its calibration, the voltage on the module grid of the bound
// AnalogIN (the terminal voltage while unbound, for the page); every sample is offered to the AnalogIN, a refused
// one again on the next pass with the newest value.  A late pass skips the missed slots instead of bursting.
void read_value(size_t i, uint32_t now_ms)
{
  RunChan &ch = s_w->rt[i];
  uint32_t sn = 0;
  uint8_t position = 0;
  AinGroup group = AinGroup::Ten;
  const bool bound = find_ain_for(s_fixed[i].id, sn, position, group);
  if (!ch.value_started || static_cast<int32_t>(now_ms - ch.next_value_ms) >= 0)
  {
    ch.next_value_ms = (!ch.value_started || now_ms - ch.next_value_ms >= kAdcValuePeriodMs)
                           ? now_ms + kAdcValuePeriodMs
                           : ch.next_value_ms + kAdcValuePeriodMs;
    ch.value_started = true;
    const int raw = analogRead(s_fixed[i].gpio);
    ch.value = raw;
    uint32_t adc_mv = 0;
    ch.has_volts = adc_cal::raw_to_mv(raw, adc_mv);
    ch.adc_error = !ch.has_volts;
    if (ch.has_volts)
    {
      const auto scale = static_cast<uint32_t>(opt(i, kEspFieldScale));
      ch.hundredths = bound ? adc_value_hundredths(adc_mv, scale, group)
                            : static_cast<int32_t>((adc_terminal_mv(adc_mv, scale) + 5) / 10);
    }
    ch.value_pending = ch.has_volts;
  }
  if (!bound)
  {
    ch.value_pending = false;
    return;
  }
  if (ch.value_pending)
  {
    grenton::PortValueEvent ev{sn, position, true, static_cast<float>(ch.hundredths) / 100.0f};
    ch.value_pending = !grenton::post_port_value(ev);
  }
}

// Reads every input channel on a pin sample pass (`pin_sample`, every cfg::kPinSampleMs; value channels on their own
// grid).  Every loop, also without a change, so an event kept after a failed insert is offered again.
void read_inputs(uint32_t now_ms, bool pin_sample)
{
  for (size_t i = 0; i < s_fixed_count; ++i)
  {
    RunChan &ch = s_w->rt[i];
    if (!in_use(i) || (ch.mode != Esp32Mode::Din && ch.mode != Esp32Mode::Ain))
    {
      continue;
    }
    if (ch.value_mode)
    {
      if constexpr (kAdc)
      {
        read_value(i, now_ms);
      }
      continue;
    }
    DinTarget target{};
    const bool bound = find_din_for(s_fixed[i].id, target, &ch.port_hint);
    update_binding(i, bound, target);
    if (!(pin_sample && sample_input(i, now_ms, bound, target)))
    {
      // A level kept after a failed insert is offered again (also between two pin samples).
      edge_submit(ch.edge, false, false, &port_lookup::post_edge, &target);
    }
  }
}

// Lua state change of the module filters: an unload (or a reload too fast to see the unload) resets every filter
// to the module's power-up state; a load offers every filtered level once.
void lua_changed_filters(bool unloaded, bool loaded)
{
  for (size_t i = 0; i < s_fixed_count; ++i)
  {
    RunChan &ch = s_w->rt[i];
    if (!ch.bound)
    {
      continue;
    }
    if (unloaded)
    {
      din_filter_lua_unloaded(ch.dinf);
    }
    if (loaded)
    {
      din_filter_lua_loaded(ch.dinf);
    }
  }
}

// Copies the state other tasks read.  If a reader holds the mutex for longer than
// cfg::kCluPlugViewLockWaitMs the update is skipped; the next loop publishes again.
void publish_view()
{
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kCluPlugViewLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  for (size_t i = 0; i < s_fixed_count; ++i)
  {
    const RunChan &ch = s_w->rt[i];
    s_w->view.mode[i] = static_cast<uint8_t>(ch.mode);
    s_w->view.available[i] = ch.available;
    s_w->view.value[i] = ch.mode == Esp32Mode::Dout ? (ch.output_state ? 1 : 0) : ch.value;
    s_w->view.has_lua[i] = ch.has_lua;
    s_w->view.lua_value[i] = ch.lua_value;
    s_w->view.value_mode[i] = ch.value_mode;
    s_w->view.has_volts[i] = ch.has_volts;
    s_w->view.hundredths[i] = ch.hundredths;
    s_w->view.scale_mv[i] = static_cast<uint16_t>(opt(i, kEspFieldScale));
    s_w->view.adc_error[i] = ch.adc_error;
  }
  if (kHasBacklight)
  {
    s_w->view.value[s_fixed_count] = s_backlight_value;
    s_w->view.has_lua[s_fixed_count] = s_backlight_has_lua;
    s_w->view.lua_value[s_fixed_count] = s_backlight_value;
  }
  s_w->view.issue_count = s_issue_count;
  const uint8_t kept = s_issue_count < cfg::kCluPlugIssueMax ? s_issue_count : cfg::kCluPlugIssueMax;
  for (uint8_t k = 0; k < kept; ++k)
  {
    s_w->view.issues[k] = s_w->issues[k];
  }
}

// Sets up the pin of channel `i` for its mode (available channels only).  An output starts at
// `level`.  Called from the cluplug task.
void setup_pin(size_t i, bool level)
{
  RunChan &ch = s_w->rt[i];
  const gpio_num_t pin = static_cast<gpio_num_t>(s_fixed[i].gpio);
  switch (ch.mode)
  {
  case Esp32Mode::Din:
    check_gpio(gpio_set_direction(pin, GPIO_MODE_INPUT), "gpio_set_direction", pin);
    // A pad without pull resistors refuses PULLUP_ONLY (IDF error at every setup): it always floats.
    check_gpio(gpio_set_pull_mode(pin, opt(i, kEspFieldPullup) != 0 && !s_fixed[i].no_pull ? GPIO_PULLUP_ONLY
                                                                                             : GPIO_FLOATING),
               "gpio_set_pull_mode", pin);
    break;
  case Esp32Mode::Dout:
    check_gpio(gpio_set_direction(pin, GPIO_MODE_OUTPUT), "gpio_set_direction", pin);
    check_gpio(gpio_set_level(pin, level ? 1 : 0), "gpio_set_level", pin);
    ch.output_state = level;
    break;
  case Esp32Mode::Ain:
    // analogRead() configures the ADC channel on first use; the pad only has to be an input.  The warm-up read
    // makes that first use here (cluplug task), so the pin sample reads only convert.
    check_gpio(gpio_set_direction(pin, GPIO_MODE_INPUT), "gpio_set_direction", pin);
    check_gpio(gpio_set_pull_mode(pin, GPIO_FLOATING), "gpio_set_pull_mode", pin);
    analogRead(s_fixed[i].gpio);
    break;
  case Esp32Mode::Off:
    break;
  }
}

// Mode and availability of channel `i` from s_w->cfg with the active board modes (not stored).  Logs a configured
// but unavailable channel (the configuration only changes on a save).  cluplug task.
bool channel_available(size_t i, Esp32Mode mode)
{
  if (mode == Esp32Mode::Off)
  {
    return false;
  }
  // A board without the adc_value feature has no analog inputs (threshold or voltage): such a channel stays
  // unavailable, and the ADC code is not built (kAdc).
  if (mode == Esp32Mode::Ain && !kAdc)
  {
    LOGW(kTag, "%s unavailable: no analog inputs on this board", s_fixed[i].id);
    return false;
  }
  // A 1-Wire bus owns its pin (docs/clu-plugins.md 4.3); a file that gives it to both loses it for both.
  if (onewire_pin_taken(s_fixed[i].gpio))
  {
    LOGW(kTag, "%s unavailable: the pin is a 1-Wire bus", s_fixed[i].id);
    return false;
  }
  const board_model::PinAllocError err = board_model::check_pin_alloc(
      s_fixed[i].gpio, esp32_pin_mode(mode), board::kSpec.pins, board::kSpec.pin_count,
      board::kSpec.functions, board::kSpec.function_count, s_board.mode);
  if (err != board_model::PinAllocError::Ok)
  {
    LOGW(kTag, "%s unavailable in this board mode (pin check %u)", s_fixed[i].id, static_cast<unsigned>(err));
    return false;
  }
  return true;
}

// Takes the mode of every channel from s_w->cfg and decides availability with the active board modes.
// Returns the number of channels in use.  With `keep_unchanged` (configure) a channel whose configuration and
// availability did not change (lib/plugins/plugins_model channel_config_changed against s_w->old_cfg) keeps its
// run-time state as it is: debounce, edge merge, value, module filter and binding go on, so an input at 1 is
// not reported again.  Every other channel starts from scratch, unbound.  cluplug task.
size_t take_modes(bool keep_unchanged)
{
  size_t used = 0;
  for (size_t i = 0; i < s_fixed_count; ++i)
  {
    const Esp32Mode mode = esp32_mode(s_w->cfg.ch[i]);
    const bool available = channel_available(i, mode);
    used += available ? 1u : 0u;
    RunChan &ch = s_w->rt[i];
    if (keep_unchanged && !channel_config_changed(s_w->old_cfg.ch[i], ch.available, s_w->cfg.ch[i], available))
    {
      continue;
    }
    // The channel starts unbound (no module filter) until read_inputs() binds it again.
    ch = RunChan{};
    ch.mode = mode;
    ch.value_mode = esp32_value_channel(s_w->cfg.ch[i]);
    ch.available = available;
  }
  return used;
}

} // namespace

// Builds the fixed channel list from the board table and creates the view mutex.  The object is
// created once, on first use (registry), before any reader can call channel_at().
EspPlugin::EspPlugin()
{
  s_view_mu = xSemaphoreCreateMutexStatic(&s_view_mu_buf);
  void *mem = psram::allocate(sizeof(Work), "esp32 plugin state", kTag);
  if (mem == nullptr)
  {
    LOGE(kTag, "plugin state alloc failed (%u B): no channels", static_cast<unsigned>(sizeof(Work)));
    return;
  }
  s_w = new (mem) Work{};
  esp32_config_defaults(board::kSpec.pins, board::kSpec.pin_count, board::kSpec.functions,
                        board::kSpec.function_count, s_w->cfg);
  s_fixed_count = s_w->cfg.count;
  for (size_t i = 0; i < s_fixed_count; ++i)
  {
    FixedChan &f = s_fixed[i];
    f.gpio = s_w->cfg.ch[i].gpio;
    std::snprintf(f.id, sizeof f.id, "%s", s_w->cfg.ch[i].id);
    std::snprintf(f.label, sizeof f.label, "GPIO%u", static_cast<unsigned>(f.gpio));
    const board_model::BoardPin *pin =
        board_model::find_pin(f.gpio, board::kSpec.pins, board::kSpec.pin_count);
    f.strapping = pin != nullptr && pin->strapping;
    f.no_pull = pin != nullptr && (pin->caps & board_model::kCapNoPull) != 0;
    f.connector = pin != nullptr ? pin->connector : "";
  }
}

// Stages: snapshot copy, modes and availability, pins (off or the level held over deep sleep), hold release.
void EspPlugin::init(const board_model::BoardConfig &board, const Esp32Config &config)
{
  if (s_w == nullptr)
  {
    return;
  }
  if (s_outputs_snap == nullptr)
  {
    s_outputs_snap = allocate_outputs_snap();
  }
  s_board = board;
  s_w->cfg = config;
  const size_t used = take_modes(false);

  // Wake-up from deep sleep with a valid record: held outputs drive the same level before the hold
  // is released, so the output does not blink (4.6).  Only a board with deep sleep can wake from it; elsewhere the
  // record and its restore are not built (Z-803).
  bool from_sleep = false;
  uint16_t held_mask = 0;
  uint16_t level_mask = 0;
  if constexpr (board::kFeatures.deep_sleep)
  {
    from_sleep = s_sleep_magic == kSleepMagic && esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_UNDEFINED;
    held_mask = s_sleep_held;
    level_mask = s_sleep_levels;
  }
  for (size_t i = 0; i < s_fixed_count; ++i)
  {
    if (!in_use(i))
    {
      continue;
    }
    const bool held = from_sleep && (held_mask & (1u << i)) != 0 && s_w->rt[i].mode == Esp32Mode::Dout;
    OutputInput in;
    in.event = OutputEvent::PowerUp;
    in.held = held;
    in.held_level = (level_mask & (1u << i)) != 0;
    setup_pin(i, output_action(in).level);
  }
  if constexpr (board::kFeatures.deep_sleep)
  {
    if (from_sleep)
    {
      for (size_t i = 0; i < s_fixed_count; ++i)
      {
        if ((held_mask & (1u << i)) != 0)
        {
          check_gpio(gpio_hold_dis(static_cast<gpio_num_t>(s_fixed[i].gpio)), "gpio_hold_dis", s_fixed[i].gpio);
        }
      }
      gpio_deep_sleep_hold_dis();
      LOGI(kTag, "outputs held over deep sleep restored (mask 0x%04x)", static_cast<unsigned>(held_mask));
    }
    s_sleep_magic = 0;
    s_sleep_held = 0;
  }
  publish_view();
  LOGI(kTag, "esp32 plugin init, %u of %u channels in use%s", static_cast<unsigned>(used),
       static_cast<unsigned>(s_fixed_count), kHasBacklight ? " + backlight" : "");
}

// Order (4.3, 4.6): pins of channels whose mode changed or that left use are reset, new modes are taken (a channel
// whose configuration did not change keeps its whole run-time state, take_modes), a changed output starts off and
// an unchanged one keeps its level, then the Lua values again in the next poll.
void EspPlugin::configure(const Esp32Config &config)
{
  if (s_w == nullptr)
  {
    return;
  }
  Esp32Mode old_mode[kEsp32MaxChannels] = {};
  bool old_used[kEsp32MaxChannels] = {};
  bool old_available[kEsp32MaxChannels] = {};
  bool old_level[kEsp32MaxChannels] = {};
  for (size_t i = 0; i < s_fixed_count; ++i)
  {
    old_mode[i] = s_w->rt[i].mode;
    old_used[i] = in_use(i);
    old_available[i] = s_w->rt[i].available;
    old_level[i] = s_w->rt[i].output_state;
  }
  s_w->old_cfg = s_w->cfg;
  s_w->cfg = config;
  const size_t used = take_modes(true);
  for (size_t i = 0; i < s_fixed_count; ++i)
  {
    if (old_used[i] && (old_mode[i] != s_w->rt[i].mode || !in_use(i)))
    {
      check_gpio(gpio_reset_pin(static_cast<gpio_num_t>(s_fixed[i].gpio)), "gpio_reset_pin", s_fixed[i].gpio);
    }
    if (in_use(i))
    {
      OutputInput in;
      in.event = OutputEvent::ConfigChange;
      in.config_changed = output_config_changed(s_w->old_cfg.ch[i], old_available[i], s_w->cfg.ch[i],
                                                s_w->rt[i].available);
      const OutputAction act = output_action(in);
      setup_pin(i, act.drive ? act.level : old_level[i]);
    }
  }
  s_force_apply = true;
  check_bindings();
  publish_view();
  LOGI(kTag, "esp32 configuration applied, %u channels in use", static_cast<unsigned>(used));
}

namespace
{

// Output direction of a pass: copies the snapshot when its sequence moved (without the copy block, logged in init(),
// there is nothing to copy into).  A copy with changed bindings (module list) checks every binding again and starts
// a new hint generation (Z-771); a copy after a DOUT value change only marks the outputs for applying.  A failed copy
// may leave the copy empty, so the hints and the binding check start again with the next one.  cluplug task.
void refresh_snapshot()
{
  const uint32_t seq = grenton::port_outputs_seq();
  if (s_outputs_snap == nullptr || seq == s_last_outputs_seq)
  {
    if (s_backlight_owner_retry)
    {
      update_backlight_owner();
    }
    return;
  }
  const uint32_t targets_before = grenton::port_targets_seq();
  if (!grenton::copy_port_outputs(*s_outputs_snap))
  {
    port_lookup::bindings_changed();
    s_checked_targets = 0xFFFFFFFFu;
    if (s_backlight_owner_retry)
    {
      update_backlight_owner();
    }
    return;
  }
  s_last_outputs_seq = seq;
  ++s_snap_gen;
  // A rebuild that raced the copy leaves its layout unknown: checked now and on the next copy (Z-863 A4-04).
  s_snap_targets = copy_targets_seq(targets_before, grenton::port_targets_seq());
  // The bindings change only with the module list (about 1.4 ms of CPU for both plugins on the KC868-A8).
  if (bindings_stale(s_checked_targets, s_snap_targets))
  {
    port_lookup::bindings_changed();
    check_bindings();
    update_backlight_owner();
  }
  s_force_apply = true;
}

} // namespace

// Stages: Lua state change, snapshot copy, outputs, inputs, view.
void EspPlugin::poll(uint32_t now_ms, bool lua_loaded, uint32_t lua_loads, bool pin_sample)
{
  if (s_w == nullptr)
  {
    return;
  }
  const bool reloaded = lua_loads != s_lua_loads;
  s_lua_loads = lua_loads;
  // Module filters: reset on an unload (also a missed one: a reload while loaded), offer after a load.
  lua_changed_filters((!lua_loaded && s_lua_loaded) || (reloaded && lua_loaded && s_lua_loaded),
                      lua_loaded && (reloaded || !s_lua_loaded));
  if (lua_loaded != s_lua_loaded)
  {
    s_lua_loaded = lua_loaded;
    if (lua_loaded)
    {
      s_force_apply = true;
    }
    else
    {
      // Lua unload (reload, req_reset, Grenton stop): the outputs keep their levels like the module's
      // (output_action LuaUnload writes nothing, 4.6); only the view stops showing Lua as driving.
      // The backlight keeps the screen as it is: its level is forgotten without a request.
      for (size_t i = 0; i < s_fixed_count; ++i)
      {
        s_w->rt[i].has_lua = false;
      }
      s_backlight = power::BacklightChannel{};
      s_backlight_value = 0;
      s_backlight_has_lua = false;
    }
  }

  refresh_snapshot();
  // While Lua is not loaded nothing is written (output_action LuaNotLoaded keeps the levels).
  if (s_force_apply && s_lua_loaded)
  {
    apply_outputs();
    s_force_apply = false;
  }

  read_inputs(now_ms, pin_sample);
  publish_view();
}

// Records the levels of the outputs in use and enables the pad hold; the backlight is not held.  Empty on a board
// without deep sleep: nothing calls it there at run time (host shutdown is gated the same way, Z-803).
void EspPlugin::hold_for_sleep()
{
  if constexpr (board::kFeatures.deep_sleep)
  {
    if (s_w == nullptr)
    {
      return;
    }
    uint16_t held = 0;
    uint16_t levels = 0;
    for (size_t i = 0; i < s_fixed_count; ++i)
    {
      if (in_use(i) && s_w->rt[i].mode == Esp32Mode::Dout)
      {
        held |= static_cast<uint16_t>(1u << i);
        if (s_w->rt[i].output_state)
        {
          levels |= static_cast<uint16_t>(1u << i);
        }
        check_gpio(gpio_hold_en(static_cast<gpio_num_t>(s_fixed[i].gpio)), "gpio_hold_en", s_fixed[i].gpio);
      }
    }
    s_sleep_held = held;
    s_sleep_levels = levels;
    s_sleep_magic = kSleepMagic;
    gpio_deep_sleep_hold_en();
    LOGI(kTag, "outputs held for deep sleep (mask 0x%04x, levels 0x%04x)", static_cast<unsigned>(held),
         static_cast<unsigned>(levels));
  }
}

// Pin channels + backlight when the image has a screen; pin channels only on a no-display image.
size_t EspPlugin::channel_count() const
{
  if (s_w == nullptr)
  {
    return 0;
  }
  return s_fixed_count + (kHasBacklight ? 1u : 0u);
}

// Pin channels only: the backlight channel, when the board has one, follows them.
size_t EspPlugin::pin_channel_count() const
{
  if (s_w == nullptr)
  {
    return 0;
  }
  return s_fixed_count;
}

// Fixed fields from s_fixed, run-time fields from the view under the mutex.
// The backlight channel is only at index s_fixed_count when kHasBacklight is true.
bool EspPlugin::channel_at(size_t index, ChannelView &out) const
{
  if (s_w == nullptr || index > s_fixed_count || (index == s_fixed_count && !kHasBacklight))
  {
    return false;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kCluPlugViewLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  out.value = s_w->view.value[index];
  out.has_lua = s_w->view.has_lua[index];
  out.lua_value = s_w->view.lua_value[index];
  if (index < s_fixed_count)
  {
    const FixedChan &f = s_fixed[index];
    const Esp32Mode mode = static_cast<Esp32Mode>(s_w->view.mode[index]);
    out.id = f.id;
    out.label = f.label;
    out.gpio = f.gpio;
    out.mode = s_w->view.mode[index];
    out.kind = esp32_channel_kind(mode, s_w->view.value_mode[index]);
    out.value_channel = s_w->view.value_mode[index];
    out.has_volts = s_w->view.has_volts[index];
    out.hundredths = s_w->view.hundredths[index];
    out.scale_mv = s_w->view.scale_mv[index];
    out.adc_error = s_w->view.adc_error[index];
    // Read live: a 1-Wire save takes the pin without a new ESP32 configuration (that channel is off).
    out.taken_by_onewire = onewire_pin_taken(f.gpio);
    out.available = s_w->view.available[index] && !out.taken_by_onewire;
    out.enabled = out.available && mode != Esp32Mode::Off;
    out.strapping = f.strapping;
    out.connector = f.connector;
    return true;
  }
  // Backlight channel (index == s_fixed_count, kHasBacklight == true).
  out.id = kBacklightId;
  out.label = "Podświetlenie";
  out.gpio = 0xFF;
  out.mode = static_cast<uint8_t>(Esp32Mode::Dout);
  out.kind = ChannelKind::DigitalOut;
  out.available = true;
  out.enabled = true;
  out.strapping = false;
  out.connector = nullptr;
  return true;
}

// The copy and its generation (cluplug task).
const grenton::PortOutputsSnapshot *EspPlugin::outputs_snapshot(uint32_t &generation, uint32_t &targets) const
{
  generation = s_snap_gen;
  targets = s_snap_targets;
  return s_outputs_snap;
}

// Count of the last published check (0 when the view is busy).
size_t EspPlugin::binding_issue_count() const
{
  if (s_w == nullptr)
  {
    return 0;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kCluPlugViewLockWaitMs));
  return lock.locked() ? s_w->view.issue_count : 0;
}

// Copy of one kept issue.
bool EspPlugin::binding_issue_at(size_t index, BindingIssueView &out) const
{
  if (s_w == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(s_view_mu, pdMS_TO_TICKS(cfg::kCluPlugViewLockWaitMs));
  if (!lock.locked() || index >= s_w->view.issue_count || index >= cfg::kCluPlugIssueMax)
  {
    return false;
  }
  out = s_w->view.issues[index];
  return true;
}

} // namespace plugins
