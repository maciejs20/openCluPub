// Implementation of the beWave object to Nr table (bewave_table.h).
#include "bewave_table.h"

#include <algorithm>
#include <utility>

namespace bewave_map
{
namespace
{

// Input source a record declares: violation first, else input_state (alarm.md 2.3).
InSource source_of(const Record &r)
{
  if (r.violation != Bit::Absent)
  {
    return InSource::Violation;
  }
  return r.input_state ? InSource::InputState : InSource::None;
}

// Copies an optional text into `dst` when present and different; returns true when it changed.
bool follow_text(std::string &dst, const std::optional<std::string> &src)
{
  if (!src || *src == dst)
  {
    return false;
  }
  dst = *src;
  return true;
}

// Takes a page field when the message carries it; an absent field keeps the last value (state only, no store change).
template <typename T> void follow_value(std::optional<T> &dst, const std::optional<T> &src)
{
  if (src)
  {
    dst = src;
  }
}

// Number range of a group kind.
std::pair<std::uint16_t, std::uint16_t> nr_range(GroupKind gk)
{
  return gk == GroupKind::Zone ? std::pair{kZoneNrFirst, kZoneNrLast} : std::pair{kSceneNrFirst, kSceneNrLast};
}

} // namespace

// Cuts at the last character start not beyond `max_bytes`.
std::string_view utf8_cut(std::string_view s, std::size_t max_bytes)
{
  if (s.size() <= max_bytes)
  {
    return s;
  }
  std::size_t cut = max_bytes;
  while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0U) == 0x80U)
  {
    --cut; // s[cut] continues a multi-byte character: the character starts earlier
  }
  return s.substr(0, cut);
}

// Stores the injected limits, quiet time and scenes switch; tables start empty.
Table::Table(const Limits &limits, std::uint32_t quiet_ms, bool scenes_on)
    : limits_(limits), quiet_ms_(quiet_ms), scenes_on_(scenes_on)
{
}

// True for an output device with an id in the scene range while scenes are on.
bool Table::used_by_scenes(const Device &d) const
{
  return scenes_on_ && d.out && d.id >= kSceneNrFirst && d.id <= kSceneNrLast;
}

// Dispatches one parsed message by kind and keeps the snapshot quiet-time clock.
bool Table::on_message(TopicKind kind, const TopicRef &ref, const Record &record, bool retained,
                       std::uint32_t now_ms)
{
  if (retained && snapshot_active_ && !complete_)
  {
    last_retained_ms_ = now_ms;
  }
  switch (kind)
  {
  case TopicKind::System:
    return on_system(record);
  case TopicKind::Device:
    return on_device(ref.id, record);
  case TopicKind::Profile:
    return on_group(GroupKind::Zone, ref.name, record, retained);
  case TopicKind::Scene:
    return on_group(GroupKind::Scene, ref.name, record, retained);
  default:
    return false;
  }
}

// System message: follows the hub MAC (alarm.md 3.3 "hub", stored as sent). Returns true when it changed.
bool Table::on_system(const Record &r)
{
  return follow_text(hub_, r.mac);
}

// Device message: creates or updates the entry keyed by `id`; returns true on a store change.
bool Table::on_device(std::uint16_t id, const Record &r)
{
  auto it = std::lower_bound(devices_.begin(), devices_.end(), id,
                             [](const Device &d, std::uint16_t v) { return d.id < v; });
  bool changed = false;
  if (it == devices_.end() || it->id != id)
  {
    if (devices_.size() >= limits_.devices)
    {
      ++over_capacity_;
      return false;
    }
    Device d;
    d.id = id;
    it = devices_.insert(it, std::move(d));
    changed = true;
  }
  Device &d = *it;
  d.seen = true;
  d.missing = false;
  changed |= follow_text(d.name, r.name);
  changed |= follow_text(d.type, r.type);
  const InSource in = source_of(r);
  const bool out = r.on_off != Bit::Absent;
  changed |= (in != d.in) || (out != d.out);
  d.in = in;
  d.out = out;
  follow_value(d.battery, r.battery);
  follow_value(d.signal, r.signal);
  follow_value(d.temperature, r.temperature);
  follow_value(d.alarm_detected, r.alarm_detected);
  if (in != InSource::None)
  {
    unknown_count_ += d.input.update(input_value(r)).count_unknown ? 1U : 0U;
  }
  if (out)
  {
    unknown_count_ += d.output.update(output_value(r)).count_unknown ? 1U : 0U;
  }
  return changed;
}

// Finds a group by key; no_sn groups and sn groups live in separate key spaces.
Group *Table::find_group(std::vector<Group> &gs, std::string_view key, bool no_sn)
{
  for (Group &g : gs)
  {
    if (g.no_sn == no_sn && g.key == key)
    {
      return &g;
    }
  }
  return nullptr;
}

// Lowest number of the kind's range not held by any entry; 0 when none is free.
std::uint16_t Table::lowest_free(GroupKind gk) const
{
  const std::vector<Group> &gs = gk == GroupKind::Zone ? zones_ : scenes_;
  const auto [first, last] = nr_range(gk);
  for (std::uint16_t n = first; n <= last; ++n)
  {
    const bool used = std::any_of(gs.begin(), gs.end(), [n](const Group &g) { return g.nr == n; });
    if (!used)
    {
      return n;
    }
  }
  return 0;
}

// Removes `topic` from every group except `keep`; a group left without topics becomes missing, one whose current
// name was that topic moves to its newest remaining topic. Returns true when a current name changed.
bool Table::detach_topic(std::vector<Group> &gs, const Group *keep, std::string_view topic)
{
  bool changed = false;
  for (Group &g : gs)
  {
    if (&g == keep)
    {
      continue;
    }
    const auto it = std::find(g.topics.begin(), g.topics.end(), topic);
    const bool held = it != g.topics.end();
    if (held)
    {
      g.topics.erase(it);
    }
    if (g.topics.empty() && (held || g.name == topic))
    {
      g.missing = true;
    }
    else if (held && g.name == topic)
    {
      g.name = g.topics.back();
      changed = true;
    }
  }
  return changed;
}

// Adds a topic name to a group; when the stale limit is reached the oldest topic other than the current is dropped.
void Table::add_topic(Group &g, std::string_view topic)
{
  if (std::find(g.topics.begin(), g.topics.end(), topic) != g.topics.end())
  {
    return;
  }
  if (g.topics.size() >= static_cast<std::size_t>(limits_.stale_topics) + 1U)
  {
    const auto old = std::find_if(g.topics.begin(), g.topics.end(), [&g](const std::string &t) { return t != g.name; });
    g.topics.erase(old != g.topics.end() ? old : g.topics.begin());
  }
  g.topics.emplace_back(topic);
}

// State of the current topic: zone Value from arming_status (unknown keeps the previous value), scene Value 0.
void Table::update_group_state(GroupKind gk, Group &g, const Record &r)
{
  if (gk == GroupKind::Scene)
  {
    g.value.update(std::uint8_t{0});
    return;
  }
  if (r.arming_status)
  {
    g.arming_text = *r.arming_status;
  }
  if (r.is_default)
  {
    g.is_default = r.is_default;
  }
  unknown_count_ += g.value.update(zone_value(r)).count_unknown ? 1U : 0U;
}

// Profile or scene message (alarm.md 3.2): key by sn (or topic name), pick the current topic, assign the lowest
// free number. Returns true on a store change.
bool Table::on_group(GroupKind gk, std::string_view topic, const Record &r, bool retained)
{
  std::vector<Group> &gs = groups(gk);
  const bool no_sn = !r.sn.has_value();
  const std::string_view key = no_sn ? topic : std::string_view(*r.sn);
  Group *g = find_group(gs, key, no_sn);
  bool changed = detach_topic(gs, g, topic);
  if (g == nullptr)
  {
    if (gs.size() >= capacity(gk))
    {
      ++over_capacity_;
      return changed;
    }
    Group fresh;
    fresh.key = std::string(key);
    fresh.no_sn = no_sn;
    gs.push_back(std::move(fresh));
    g = &gs.back();
    changed = true;
  }
  g->seen = true;
  g->missing = false;
  add_topic(*g, topic);
  const bool make_current = !retained || !g->live_seen || g->name.empty();
  g->live_seen |= !retained;
  if (make_current && g->name != topic)
  {
    g->name = std::string(topic);
    changed = true;
  }
  if (g->nr == 0)
  {
    g->nr = lowest_free(gk);
    changed |= g->nr != 0;
  }
  if (g->name == topic)
  {
    update_group_state(gk, *g, r);
  }
  return changed;
}

// Empty payload: device → missing; profile/scene → topic removed (see header).
bool Table::on_empty(TopicKind kind, const TopicRef &ref)
{
  if (kind == TopicKind::Device)
  {
    for (Device &d : devices_)
    {
      if (d.id == ref.id)
      {
        d.missing = true;
      }
    }
    return false;
  }
  if (kind == TopicKind::Profile || kind == TopicKind::Scene)
  {
    return detach_topic(groups(kind == TopicKind::Profile ? GroupKind::Zone : GroupKind::Scene), nullptr, ref.name);
  }
  return false;
}

// Marks every entry unseen and starts the quiet-time clock.
void Table::begin_snapshot(std::uint32_t now_ms)
{
  snapshot_active_ = true;
  complete_ = false;
  last_retained_ms_ = now_ms;
  for (Device &d : devices_)
  {
    d.seen = false;
  }
  for (std::vector<Group> *gs : {&zones_, &scenes_})
  {
    for (Group &g : *gs)
    {
      g.seen = false;
    }
  }
}

// Completes the snapshot after the quiet time (unsigned arithmetic survives a wrap of now_ms).
bool Table::poll(std::uint32_t now_ms)
{
  if (!snapshot_active_ || complete_ || now_ms - last_retained_ms_ < quiet_ms_)
  {
    return false;
  }
  complete_ = true;
  snapshot_done_ = true;
  snapshot_ms_ = now_ms;
  for (Device &d : devices_)
  {
    d.missing |= !d.seen;
  }
  for (std::vector<Group> *gs : {&zones_, &scenes_})
  {
    for (Group &g : *gs)
    {
      g.missing |= !g.seen;
    }
  }
  return true;
}

// Removes a missing entry; the freed number goes to the next new object.
ForgetResult Table::forget(TopicKind kind, std::uint16_t nr)
{
  if (kind == TopicKind::Device)
  {
    const auto it = std::find_if(devices_.begin(), devices_.end(), [nr](const Device &d) { return d.id == nr; });
    if (it == devices_.end())
    {
      return ForgetResult::NotFound;
    }
    if (!it->missing)
    {
      return ForgetResult::NotMissing;
    }
    devices_.erase(it);
    return ForgetResult::Ok;
  }
  if (kind != TopicKind::Profile && kind != TopicKind::Scene)
  {
    return ForgetResult::NotFound;
  }
  std::vector<Group> &gs = groups(kind == TopicKind::Profile ? GroupKind::Zone : GroupKind::Scene);
  const auto it = std::find_if(gs.begin(), gs.end(), [nr](const Group &g) { return nr != 0 && g.nr == nr; });
  if (it == gs.end())
  {
    return ForgetResult::NotFound;
  }
  if (!it->missing)
  {
    return ForgetResult::NotMissing;
  }
  gs.erase(it);
  return ForgetResult::Ok;
}

// Drops all content and counters; the limits and switches stay.
void Table::clear()
{
  hub_.clear();
  devices_.clear();
  zones_.clear();
  scenes_.clear();
  snapshot_active_ = false;
  complete_ = false;
  over_capacity_ = 0;
  unknown_count_ = 0;
}

// Replaces the content with entries validated by load_json; devices are kept sorted by id.
void Table::load(std::string hub, std::vector<Device> devices, std::vector<Group> zones, std::vector<Group> scenes)
{
  clear();
  hub_ = std::move(hub);
  devices_ = std::move(devices);
  std::sort(devices_.begin(), devices_.end(), [](const Device &a, const Device &b) { return a.id < b.id; });
  zones_ = std::move(zones);
  scenes_ = std::move(scenes);
}

} // namespace bewave_map
