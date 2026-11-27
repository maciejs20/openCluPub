// beWave hub MQTT topics (docs/gate-alarm/alarm.md 3.5, 6.3): classification of a received state topic below the hub
// publish prefix and construction of command topics below the subscribe prefix. Pure functions, no state, any task.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace bewave_map
{

// Kind of a topic received from the hub.
enum class TopicKind : std::uint8_t
{
  System,  // <P>/system/tx
  Device,  // <P>/devices/<id>/tx, id decimal 1-65535
  Profile, // <P>/alarms/<name>/tx
  Scene,   // <P>/scenes/<name>/tx
  Other,   // anything else (other prefix, other subtree, rx topics)
  Invalid, // devices/<x>/tx with an id that is not a decimal 1-65535
};

// What a topic names: the device id (Device) or the object name (Profile, Scene; a view into the topic).
struct TopicRef
{
  std::uint16_t id = 0;
  std::string_view name;
};

// Highest device id a topic may carry (16-bit id field).
inline constexpr std::uint32_t kMaxDeviceId = 65535;

// Classifies `topic` below `pub_prefix`; fills `out` for Device/Profile/Scene. Returns the kind.
TopicKind classify(std::string_view topic, std::string_view pub_prefix, TopicRef &out);

// False when `name` holds an MQTT wildcard (`+` or `#`) and therefore cannot appear in a publish topic.
bool publishable(std::string_view name);

// Writes the command topic for `kind` (Device: `<S>/devices/<id>/rx`, Profile: `<S>/alarms/<name>/rx`, Scene:
// `<S>/scenes/<name>/rx`) NUL-terminated into `out`. Returns false (out unchanged except possibly empty) when the
// kind has no command topic, `sub_prefix` is empty (M4: never "/alarms/…" at the broker root) or the text with its
// NUL does not fit `cap`.
bool command_topic(TopicKind kind, std::string_view sub_prefix, std::uint16_t id, std::string_view name, char *out,
                   std::size_t cap);

} // namespace bewave_map
