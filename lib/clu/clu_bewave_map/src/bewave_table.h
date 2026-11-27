// The beWave object to Satel Nr table (docs/gate-alarm/alarm.md 2.5, 3.2-3.4): devices keyed by their topic id,
// profiles (zone Nr 1-32) and scenes (output Nr 201-256) keyed by the raw `sn` text, the retained snapshot with its
// quiet-time end, missing entries and "Forget". Capacities come from the caller (board limits), never from this
// library; tables grow on demand up to them. Thread safety: not thread-safe; one owning task (the GATE ALARM MQTT
// receive path) uses a Table.
#pragma once

#include "bewave_parse.h"
#include "bewave_topic.h"
#include "bewave_values.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bewave_map
{

// Satel number ranges (alarm.md 3.2, 2.5).
inline constexpr std::uint16_t kMaxSatelDevice = 256;
inline constexpr std::uint16_t kZoneNrFirst = 1;
inline constexpr std::uint16_t kZoneNrLast = 32;
inline constexpr std::uint16_t kSceneNrFirst = 201;
inline constexpr std::uint16_t kSceneNrLast = 256;

// Capacities injected by the caller.
struct Limits
{
  std::uint16_t devices = 0;      // device entries kept
  std::uint16_t zones = 0;        // profile entries kept (with or without Nr)
  std::uint16_t scenes = 0;       // scene entries kept (with or without Nr)
  std::uint16_t stale_topics = 0; // topics kept per profile/scene besides the current one
  std::uint8_t name_bytes = 0;    // display copy length of a name (UTF-8 bytes)
};

// Input source of a device, persisted as "in" (alarm.md 3.3).
enum class InSource : std::uint8_t
{
  None,
  Violation,
  InputState,
};

// One device (key: topic id).
struct Device
{
  std::uint16_t id = 0;
  std::string name; // full name
  std::string type;
  InSource in = InSource::None;
  bool out = false;     // device has on_off
  bool missing = false; // not seen in a complete snapshot or its topic was cleared
  bool seen = false;    // seen since the last begin_snapshot
  TrackedValue input;
  TrackedValue output;
  // Page fields of the last message that carried them (alarm.md 3.6); nullopt = never sent.
  std::optional<std::int32_t> battery;
  std::optional<std::int32_t> signal;
  std::optional<float> temperature;
  std::optional<std::int32_t> alarm_detected;
};

// Profile (zone) or scene.
enum class GroupKind : std::uint8_t
{
  Zone,
  Scene,
};

// One profile or scene (key: raw sn text, or its topic name when the message had no sn).
struct Group
{
  std::uint16_t nr = 0; // 0 = no free number
  std::string key;      // sn text, or the topic name when no_sn
  bool no_sn = false;
  std::string name;                // current full topic name (commands go there)
  std::vector<std::string> topics; // topic names seen this session; all but `name` are stale
  bool live_seen = false;          // a live message arrived; current = last live topic
  bool missing = false;
  bool seen = false;
  TrackedValue value;               // SatelZone Value (scenes: always 0 once seen)
  std::string arming_text;          // raw arming_status for the page
  std::optional<std::int32_t> is_default;
};

// Result of Table::forget.
enum class ForgetResult : std::uint8_t
{
  Ok,
  NotMissing,
  NotFound,
};

// Cuts `s` to at most `max_bytes` bytes at a UTF-8 character boundary.
std::string_view utf8_cut(std::string_view s, std::size_t max_bytes);

class Table
{
public:
  // `quiet_ms`: a snapshot is complete when no retained message arrived for this long; `scenes_on`: switch
  // gate_alarm_scenes (output Nr 201-256 belong to scenes).
  Table(const Limits &limits, std::uint32_t quiet_ms, bool scenes_on);

  // Changes the scenes switch.
  void set_scenes(bool on) { scenes_on_ = on; }
  bool scenes_on() const { return scenes_on_; }

  // Feeds one parsed message. Returns true when the store content changed (new object, rename, type or source
  // change, number assigned, hub changed); state-only changes return false.
  bool on_message(TopicKind kind, const TopicRef &ref, const Record &record, bool retained, std::uint32_t now_ms);

  // Feeds an empty payload: removes that topic; an object left without topics is missing at once. Returns true
  // when the store content changed (the current name moved to another topic).
  bool on_empty(TopicKind kind, const TopicRef &ref);

  // Starts a snapshot (call at subscribe): every entry becomes unseen.
  void begin_snapshot(std::uint32_t now_ms);

  // Ends the snapshot when the quiet time has passed since the last retained message: every unseen entry becomes
  // missing (Nr kept). Returns true only at the call that completed it.
  bool poll(std::uint32_t now_ms);
  bool snapshot_complete() const { return complete_; }
  // Time (now_ms clock) at which the last snapshot completed; false when none completed yet.
  bool snapshot_ms(std::uint32_t &out) const
  {
    out = snapshot_ms_;
    return snapshot_done_;
  }

  // Removes a missing entry (`nr`: device id, zone or scene Nr) and frees its number.
  ForgetResult forget(TopicKind kind, std::uint16_t nr);

  // Empties the table (hub, entries, counters).
  void clear();

  // Replaces the content with loaded entries (bewave_store); entries are unseen and not missing.
  void load(std::string hub, std::vector<Device> devices, std::vector<Group> zones, std::vector<Group> scenes);

  const std::string &hub() const { return hub_; }
  const std::vector<Device> &devices() const { return devices_; } // ascending id
  const std::vector<Group> &zones() const { return zones_; }
  const std::vector<Group> &scenes() const { return scenes_; }
  const Limits &limits() const { return limits_; }

  // Objects refused because a table was full.
  std::uint32_t over_capacity() const { return over_capacity_; }
  // Unknown values counted (once per object until a known value returns).
  std::uint32_t unknown_count() const { return unknown_count_; }

  // Display copy of a name (cut to name_bytes at a character boundary).
  std::string_view display_name(std::string_view full) const { return utf8_cut(full, limits_.name_bytes); }

  // Device id above the Satel range: listed, no Nr.
  static bool outside_range(const Device &d) { return d.id > kMaxSatelDevice; }
  // Output device whose id belongs to the scene numbers while scenes are on.
  bool used_by_scenes(const Device &d) const;
  // Device offered as SatelOutput.
  bool offered_output(const Device &d) const { return d.out && !outside_range(d) && !used_by_scenes(d); }
  // Device offered as SatelInput.
  static bool offered_input(const Device &d) { return d.in != InSource::None && !outside_range(d); }

private:
  bool on_system(const Record &r);
  bool on_device(std::uint16_t id, const Record &r);
  bool on_group(GroupKind gk, std::string_view topic, const Record &r, bool retained);
  bool detach_topic(std::vector<Group> &groups, const Group *keep, std::string_view topic);
  void add_topic(Group &g, std::string_view topic);
  void update_group_state(GroupKind gk, Group &g, const Record &r);
  Group *find_group(std::vector<Group> &groups, std::string_view key, bool no_sn);
  std::uint16_t lowest_free(GroupKind gk) const;
  std::vector<Group> &groups(GroupKind gk) { return gk == GroupKind::Zone ? zones_ : scenes_; }
  std::uint16_t capacity(GroupKind gk) const { return gk == GroupKind::Zone ? limits_.zones : limits_.scenes; }

  Limits limits_;
  std::uint32_t quiet_ms_;
  bool scenes_on_;
  std::string hub_;
  std::vector<Device> devices_;
  std::vector<Group> zones_;
  std::vector<Group> scenes_;
  bool snapshot_active_ = false;
  bool complete_ = false;
  bool snapshot_done_ = false;
  std::uint32_t snapshot_ms_ = 0;
  std::uint32_t last_retained_ms_ = 0;
  std::uint32_t over_capacity_ = 0;
  std::uint32_t unknown_count_ = 0;
};

} // namespace bewave_map
