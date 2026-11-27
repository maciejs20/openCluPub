// Implementation of the persisted beWave mapping format v1 (bewave_store.h).
#include "bewave_store.h"

#include <ArduinoJson.h>

#include <set>
#include <string>
#include <utility>
#include <vector>

#include "text_blank.h"

namespace bewave_map
{
namespace
{

constexpr const char *kInViolation = "violation";
constexpr const char *kInInputState = "input_state";

// Appends the numbered groups to a JSON array.
void write_groups(JsonArray arr, const std::vector<Group> &gs)
{
  for (const Group &g : gs)
  {
    if (g.nr == 0)
    {
      continue;
    }
    JsonObject o = arr.add<JsonObject>();
    o["nr"] = g.nr;
    if (g.no_sn)
    {
      o["sn"] = nullptr;
    }
    else
    {
      o["sn"] = g.key;
    }
    o["name"] = g.name;
  }
}

// Reads one zone or scene entry; false on wrong types, Nr outside the kind's range, bad sn or empty name.
bool read_group(JsonVariantConst e, GroupKind gk, Group &g)
{
  const JsonVariantConst nr = e["nr"];
  const JsonVariantConst sn = e["sn"];
  const JsonVariantConst name = e["name"];
  if (!e.is<JsonObjectConst>() || !nr.is<int>() || !name.is<const char *>() ||
      (!sn.isNull() && !sn.is<const char *>()))
  {
    return false;
  }
  const int n = nr.as<int>();
  const int first = gk == GroupKind::Zone ? kZoneNrFirst : kSceneNrFirst;
  const int last = gk == GroupKind::Zone ? kZoneNrLast : kSceneNrLast;
  g.no_sn = sn.isNull();
  g.name = name.as<const char *>();
  g.key = g.no_sn ? g.name : std::string(sn.as<const char *>());
  g.nr = static_cast<std::uint16_t>(n);
  return n >= first && n <= last && (g.no_sn || core_text::all_digits(g.key)) && !g.name.empty();
}

// Reads the groups of one kind; false on any damage (entry, duplicate Nr or key, capacity).
bool read_groups(JsonVariantConst v, GroupKind gk, std::uint16_t cap, std::vector<Group> &out)
{
  if (!v.is<JsonArrayConst>())
  {
    return false;
  }
  std::set<std::uint16_t> nrs;
  std::set<std::pair<bool, std::string>> keys;
  for (JsonVariantConst e : v.as<JsonArrayConst>())
  {
    Group g;
    if (!read_group(e, gk, g) || !nrs.insert(g.nr).second || !keys.insert({g.no_sn, g.key}).second ||
        out.size() >= cap)
    {
      return false;
    }
    out.push_back(std::move(g));
  }
  return true;
}

// Reads one device; false on damage.
bool read_device(JsonVariantConst e, Device &d)
{
  const JsonVariantConst id = e["id"];
  const JsonVariantConst in = e["in"];
  if (!e.is<JsonObjectConst>() || !id.is<int>() || !e["name"].is<const char *>() || !e["type"].is<const char *>() ||
      !e["out"].is<bool>() || (!in.isNull() && !in.is<const char *>()))
  {
    return false;
  }
  const int n = id.as<int>();
  if (n < 1 || n > static_cast<int>(kMaxDeviceId))
  {
    return false;
  }
  d.id = static_cast<std::uint16_t>(n);
  d.name = e["name"].as<const char *>();
  d.type = e["type"].as<const char *>();
  d.out = e["out"].as<bool>();
  if (in.isNull())
  {
    d.in = InSource::None;
    return true;
  }
  const std::string_view s = in.as<const char *>();
  d.in = s == kInViolation ? InSource::Violation : InSource::InputState;
  return s == kInViolation || s == kInInputState;
}

// Reads every device; false on damage, duplicate id or capacity.
bool read_devices(JsonVariantConst v, std::uint16_t cap, std::vector<Device> &out)
{
  if (!v.is<JsonArrayConst>())
  {
    return false;
  }
  std::set<std::uint16_t> ids;
  for (JsonVariantConst e : v.as<JsonArrayConst>())
  {
    Device d;
    if (!read_device(e, d) || !ids.insert(d.id).second || out.size() >= cap)
    {
      return false;
    }
    out.push_back(std::move(d));
  }
  return true;
}

} // namespace

// Builds the v1 document and serialises it when it fits `cap`.
bool write_json(const Table &table, char *out, std::size_t cap, std::size_t &len)
{
  len = 0;
  JsonDocument doc;
  doc["v"] = kStoreVersion;
  doc["hub"] = table.hub();
  write_groups(doc["zones"].to<JsonArray>(), table.zones());
  write_groups(doc["scenes"].to<JsonArray>(), table.scenes());
  JsonArray devs = doc["devices"].to<JsonArray>();
  for (const Device &d : table.devices())
  {
    JsonObject o = devs.add<JsonObject>();
    o["id"] = d.id;
    o["name"] = d.name;
    o["type"] = d.type;
    if (d.in == InSource::None)
    {
      o["in"] = nullptr;
    }
    else
    {
      o["in"] = d.in == InSource::Violation ? kInViolation : kInInputState;
    }
    o["out"] = d.out;
  }
  if (out == nullptr || doc.overflowed() || measureJson(doc) >= cap)
  {
    return false;
  }
  len = serializeJson(doc, out, cap);
  return true;
}

// Validates the whole document before touching the table; any damage leaves it empty.
LoadResult load_json(std::string_view text, Table &table)
{
  table.clear();
  JsonDocument doc;
  if (deserializeJson(doc, text.data(), text.size()) || !doc["v"].is<int>() || doc["v"].as<int>() != kStoreVersion ||
      !doc["hub"].is<const char *>())
  {
    return LoadResult::Damaged;
  }
  std::vector<Group> zones;
  std::vector<Group> scenes;
  std::vector<Device> devices;
  const Limits &lim = table.limits();
  if (!read_groups(doc["zones"], GroupKind::Zone, lim.zones, zones) ||
      !read_groups(doc["scenes"], GroupKind::Scene, lim.scenes, scenes) ||
      !read_devices(doc["devices"], lim.devices, devices))
  {
    return LoadResult::Damaged;
  }
  table.load(doc["hub"].as<const char *>(), std::move(devices), std::move(zones), std::move(scenes));
  return LoadResult::Ok;
}

} // namespace bewave_map
