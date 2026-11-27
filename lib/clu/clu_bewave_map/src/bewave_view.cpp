// Implementation of the GATE ALARM web view (bewave_view.h).
#include "bewave_view.h"

#include "bewave_command.h"
#include "bewave_topic.h"

#include <ArduinoJson.h>

#include <cstring>
#include <string>

namespace bewave_map
{
namespace
{

// Writes pieces to the sink and remembers whether it stopped.
class Out
{
public:
  explicit Out(const ViewSink &sink) : sink_(sink) {}

  // Writes a literal piece.
  void raw(const char *text) { put(text, std::strlen(text)); }

  // Writes `doc`; with `open` the closing brace is left out, so more members can follow.
  void doc(const JsonDocument &d, bool open = false)
  {
    std::string s;
    serializeJson(d, s);
    if (open && !s.empty())
    {
      s.pop_back();
    }
    put(s.data(), s.size());
  }

  // Starts the array `key` (",\"key\":[").
  void begin_array(const char *key)
  {
    raw(",\"");
    raw(key);
    raw("\":[");
    first_ = true;
  }

  // Writes one array element, comma-separated.
  void element(const JsonDocument &d)
  {
    if (!first_)
    {
      raw(",");
    }
    first_ = false;
    doc(d);
  }

  bool ok() const { return ok_; }

private:
  // Hands one piece to the sink unless it already stopped.
  void put(const char *text, std::size_t len)
  {
    if (ok_ && len > 0)
    {
      ok_ = sink_(text, len);
    }
  }

  const ViewSink &sink_;
  bool ok_ = true;
  bool first_ = true;
};

// Sets `key` to `text`, or null when it is empty.
void text_or_null(JsonObject o, const char *key, const std::string &text)
{
  if (text.empty())
  {
    o[key] = nullptr;
  }
  else
  {
    o[key] = text;
  }
}

// Sets `key` to a tracked value, or null before the first known value.
void value_or_null(JsonObject o, const char *key, const TrackedValue &v)
{
  if (v.value < 0)
  {
    o[key] = nullptr;
  }
  else
  {
    o[key] = v.value;
  }
}

// Sets `key` to an optional page field, or null when it was never sent.
template <typename T> void optional_or_null(JsonObject o, const char *key, const std::optional<T> &v)
{
  if (v)
  {
    o[key] = *v;
  }
  else
  {
    o[key] = nullptr;
  }
}

// Sets `key` to the seconds of a time of the now_ms clock, or null when `known` is false.
void time_or_null(JsonObject o, const char *key, bool known, std::uint32_t ms)
{
  if (known)
  {
    o[key] = ms / 1000U;
  }
  else
  {
    o[key] = nullptr;
  }
}

// Header: State, LastError, hub, times, snapshot, counters and the enabled controls.
void write_header(Out &out, const Mapper &m, const ViewExtras &x)
{
  JsonDocument d;
  const Link &l = m.link();
  d["state"] = l.state();
  d["last_error"] = static_cast<std::uint8_t>(l.last_error());
  JsonObject hub = d["hub"].to<JsonObject>();
  text_or_null(hub, "name", m.hub_name());
  text_or_null(hub, "fw", m.hub_fw());
  text_or_null(hub, "mac", l.seen());
  text_or_null(hub, "stored", m.table().hub());
  hub["confirmed"] = l.hub_ok();
  hub["other"] = l.other_hub();
  std::uint32_t ms = 0;
  const bool live = l.last_live_ms(ms);
  time_or_null(d.as<JsonObject>(), "live_at", live, ms);
  const bool snap = m.table().snapshot_ms(ms);
  time_or_null(d.as<JsonObject>(), "snapshot_at", snap, ms);
  d["snapshot_complete"] = m.table().snapshot_complete();
  d["scenes_on"] = m.table().scenes_on();
  JsonObject c = d["counters"].to<JsonObject>();
  c["messages"] = m.counters().messages;
  c["coalesced"] = m.queue().counters().coalesced;
  c["oversize"] = x.oversize;
  c["unknown"] = m.table().unknown_count();
  c["unknown_topics"] = m.counters().unknown;
  c["over_capacity"] = m.table().over_capacity();
  c["sent"] = m.queue().counters().sent;
  c["refused"] = m.queue().counters().refused;
  c["dropped"] = m.queue().counters().dropped;
  c["unconfirmed"] = m.queue().counters().unconfirmed;
  const MapperSettings &s = m.settings();
  JsonObject ctl = d["controls"].to<JsonObject>();
  ctl["arm"] = s.switches.arm;
  ctl["disarm"] = s.switches.disarm;
  ctl["outputs"] = s.switches.outputs;
  ctl["scenes"] = s.switches.scenes;
  ctl["code_set"] = !s.local_code.empty();
  out.doc(d, true);
}

// The numbered zones or scenes; zones carry arming, Value, default flag, unknown flag and the stale topics.
void write_groups(Out &out, const Mapper &m, const std::vector<Group> &gs, bool zones)
{
  const Table &t = m.table();
  out.begin_array(zones ? "zones" : "scenes");
  for (const Group &g : gs)
  {
    if (g.nr == 0)
    {
      continue;
    }
    JsonDocument d;
    JsonObject o = d.to<JsonObject>();
    o["nr"] = g.nr;
    o["name"] = std::string(t.display_name(g.name));
    if (zones)
    {
      text_or_null(o, "arming", std::string(t.display_name(g.arming_text)));
      value_or_null(o, "value", g.value);
      o["unknown"] = g.value.latch.latched();
      if (g.is_default)
      {
        o["default"] = *g.is_default != 0;
      }
      else
      {
        o["default"] = nullptr;
      }
    }
    o["missing"] = g.missing;
    if (zones)
    {
      JsonArray stale = o["stale"].to<JsonArray>();
      for (const std::string &topic : g.topics)
      {
        if (topic != g.name)
        {
          stale.add(std::string(t.display_name(topic)));
        }
      }
    }
    out.element(d);
  }
  out.raw("]");
}

// Input source text of a device.
const char *source_text(InSource in)
{
  return in == InSource::Violation ? "violation" : "input_state";
}

// Devices offered as SatelInput.
void write_inputs(Out &out, const Table &t)
{
  out.begin_array("inputs");
  for (const Device &dev : t.devices())
  {
    if (!Table::offered_input(dev))
    {
      continue;
    }
    JsonDocument d;
    JsonObject o = d.to<JsonObject>();
    o["nr"] = dev.id;
    o["name"] = std::string(t.display_name(dev.name));
    o["type"] = std::string(t.display_name(dev.type));
    o["src"] = source_text(dev.in);
    value_or_null(o, "value", dev.input);
    o["unknown"] = dev.input.latch.latched();
    optional_or_null(o, "battery", dev.battery);
    optional_or_null(o, "signal", dev.signal);
    optional_or_null(o, "temperature", dev.temperature);
    optional_or_null(o, "alarm_detected", dev.alarm_detected);
    o["missing"] = dev.missing;
    out.element(d);
  }
  out.raw("]");
}

// Devices offered as SatelOutput.
void write_outputs(Out &out, const Table &t)
{
  out.begin_array("outputs");
  for (const Device &dev : t.devices())
  {
    if (!t.offered_output(dev))
    {
      continue;
    }
    JsonDocument d;
    JsonObject o = d.to<JsonObject>();
    o["nr"] = dev.id;
    o["name"] = std::string(t.display_name(dev.name));
    o["type"] = std::string(t.display_name(dev.type));
    value_or_null(o, "value", dev.output);
    o["unknown"] = dev.output.latch.latched();
    o["missing"] = dev.missing;
    out.element(d);
  }
  out.raw("]");
}

// One problem entry: kind, table ("device", "zone", "scene"), number (null without one), name, missing flag.
void problem(Out &out, ProblemKind k, const char *of, std::uint16_t nr, std::string_view name, bool missing)
{
  JsonDocument d;
  JsonObject o = d.to<JsonObject>();
  o["kind"] = problem_text(k);
  o["of"] = of;
  if (nr == 0)
  {
    o["nr"] = nullptr;
  }
  else
  {
    o["nr"] = nr;
  }
  o["name"] = std::string(name);
  o["missing"] = missing;
  out.element(d);
}

// Problems of the zones or scenes: no free number, no sn, a name that cannot be published or is too long.
void group_problems(Out &out, const Mapper &m, const std::vector<Group> &gs, bool zones)
{
  const Table &t = m.table();
  const char *of = zones ? "zone" : "scene";
  const TargetKind k = zones ? TargetKind::Zone : TargetKind::Scene;
  char topic[kPublishTopicMax];
  for (const Group &g : gs)
  {
    const std::string_view name = t.display_name(g.name);
    if (g.nr == 0)
    {
      problem(out, ProblemKind::NoFreeNr, of, 0, name, g.missing);
    }
    if (g.no_sn)
    {
      problem(out, ProblemKind::NoSn, of, g.nr, name, g.missing);
    }
    if (!publishable(g.name))
    {
      problem(out, ProblemKind::NotPublishable, of, g.nr, name, g.missing);
    }
    else if (!m.settings().sub_prefix.empty() &&
             !target_topic(k, m.settings().sub_prefix, g.nr, g.name, topic, m.topic_cap()))
    {
      problem(out, ProblemKind::NameTooLong, of, g.nr, name, g.missing);
    }
  }
}

// Problems of the table: devices outside the range or used by scenes, then the zones and scenes (scenes only when
// they are on).
void write_problems(Out &out, const Mapper &m)
{
  const Table &t = m.table();
  out.begin_array("problems");
  for (const Device &dev : t.devices())
  {
    if (Table::outside_range(dev))
    {
      problem(out, ProblemKind::OutsideRange, "device", dev.id, t.display_name(dev.name), dev.missing);
    }
    else if (t.used_by_scenes(dev))
    {
      problem(out, ProblemKind::UsedByScenes, "device", dev.id, t.display_name(dev.name), dev.missing);
    }
  }
  group_problems(out, m, t.zones(), true);
  if (t.scenes_on())
  {
    group_problems(out, m, t.scenes(), false);
  }
  out.raw("]");
}

// The Jablotron objects of om.lua.
void write_unsupported(Out &out, const ViewExtras &x)
{
  out.raw(",\"unsupported\":");
  JsonDocument d;
  JsonArray a = d.to<JsonArray>();
  for (std::size_t i = 0; i < x.unsupported_count && x.unsupported != nullptr; ++i)
  {
    if (x.unsupported[i] != nullptr)
    {
      a.add(x.unsupported[i]);
    }
  }
  out.doc(d);
}

} // namespace

// Fixed texts of the page and API.
const char *problem_text(ProblemKind k)
{
  switch (k)
  {
  case ProblemKind::OutsideRange:
    return "outside_range";
  case ProblemKind::NoFreeNr:
    return "no_free_nr";
  case ProblemKind::UsedByScenes:
    return "used_by_scenes";
  case ProblemKind::NameTooLong:
    return "name_too_long";
  case ProblemKind::NotPublishable:
    return "not_publishable";
  case ProblemKind::NoSn:
    break;
  }
  return "no_sn";
}

// Header, then one array at a time, each element serialised on its own (small documents, streamed).
bool view_json(const Mapper &m, const ViewExtras &extras, const ViewSink &sink)
{
  Out out(sink);
  write_header(out, m, extras);
  write_groups(out, m, m.table().zones(), true);
  if (m.table().scenes_on())
  {
    write_groups(out, m, m.table().scenes(), false);
  }
  write_inputs(out, m.table());
  write_outputs(out, m.table());
  write_problems(out, m);
  write_unsupported(out, extras);
  out.raw("}");
  return out.ok();
}

} // namespace bewave_map
