#pragma once

// Channel kinds of the connection plugins and the check of a module port binding against them
// (docs/clu-plugins.md 4.2, 4.4).  A port of the module list names a plugin channel in its
// `target` ("esp32/gpio6"); this file decides whether the kinds match and what irregularity a
// binding has.  A binding to a missing or disabled channel is not a save error of the module list:
// the port does not work and the dashboard shows the irregularity (4.4).
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <cstddef>
#include <cstdint>

namespace plugins
{

// Channel kind (docs/clu-plugins.md 4.2).
enum class ChannelKind : uint8_t
{
  DigitalIn = 0, // digital input (GPIO, button)
  DigitalOut,    // digital output (GPIO)
  ValueIn,       // analog input value (ADC)
  ValueOut,      // analog output value (PWM, DAC)
  AnalogValue,   // analog input as a voltage (ESP32 mode "ain" with "value": an ANALOG_DIN AnalogIN source)
};

// Direction of a module port as the binding sees it (mirrors grenton::devices::PortKind; the
// firmware converts, so this library does not depend on the module list library).
enum class PortDir : uint8_t
{
  In = 0, // DIN: an input of the module
  Out,    // DOUT: an output of the module
  Value,  // a value port (e.g. bus voltage)
};

// True when a channel of kind `kind` may be bound to a port of direction `dir` (table in 4.4):
// DigitalIn -> In, DigitalOut -> Out, ValueIn -> In (through the channel's threshold),
// ValueOut -> Out or Value, AnalogValue -> Value (the port and range check of adc_value.h comes on top).
bool binding_compatible(ChannelKind kind, PortDir dir);

// Irregularity of one port binding.
enum class BindingIssue : uint8_t
{
  None = 0,        // no plugin binding (empty target or a screen element) or a valid binding
  BadTarget,       // the target looks like a plugin binding but its syntax is wrong
  UnknownPlugin,   // no plugin with this id
  UnknownChannel,  // the plugin has no such channel
  ChannelDisabled, // the channel exists but is disabled or unavailable
  KindMismatch,    // the channel kind does not fit the port direction
  RangeMismatch,   // a value channel whose voltage range does not fit the AnalogIN it feeds (adc_value.h)
};

// One channel as the binding check sees it.
struct ChannelRef
{
  const char *id = nullptr;
  ChannelKind kind = ChannelKind::DigitalIn;
  bool enabled = false;
};

// Checks the binding `target` of a port with direction `dir`.  `plugin_id` is the id of the only
// plugin there is ("esp32") and `channels` its channel list.  A target without '/' names a screen
// element (button3, led.3) and has no issue here.
BindingIssue check_binding(const char *target, PortDir dir, const char *plugin_id, const ChannelRef *channels,
                           std::size_t count);

// True when `target` names channel `channel_id` of plugin `plugin_id` ("<plugin>/<channel>").
bool target_names_channel(const char *target, const char *plugin_id, const char *channel_id);

// Place of the port that names one channel in the outputs snapshot copy of the cluplug plugins, found in binding
// generation `gen` of that copy (Z-771).  Within one generation the copy keeps its targets and its module order
// (both change only with the module list), so the next lookup of the channel takes the place from here instead of
// comparing the target of every port.  `found` false = no port names the channel.
struct PortHint
{
  uint32_t gen = UINT32_MAX;
  uint8_t module = 0;
  uint8_t port = 0;
  bool found = false;
};

// Whether `hint` answers a lookup in a copy of binding generation `gen` that has `module_count` modules and, for a
// found place, `port_count` ports in module `hint.module` (the caller passes 0 when that module is past the copy):
// the generation matches and a found place lies inside the copy.
bool port_hint_usable(const PortHint &hint, uint32_t gen, uint8_t module_count, uint8_t port_count);

// True when `target` is a binding of plugin `plugin_id` ("<plugin_id>/<anything>").  A plugin checks
// only its own bindings; a binding of another plugin is that plugin's concern.
bool target_in_plugin(const char *target, const char *plugin_id);

// True when `target` is a binding of any of the `n` plugin ids in `ids` (a nullptr entry = plugin absent on this
// board, skipped).  One check for "owned by another plugin" so a new plugin id is not missed (Z-863 A4-02).
bool target_in_any_plugin(const char *target, const char *const *ids, std::size_t n);

// API text of an issue ("none", "bad_target", "unknown_plugin", "unknown_channel", "channel_disabled",
// "kind_mismatch", "range_mismatch"; docs/api.md).
const char *binding_issue_name(BindingIssue issue);

} // namespace plugins
