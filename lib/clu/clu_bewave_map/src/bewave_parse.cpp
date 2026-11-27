// Implementation of the beWave payload parser (bewave_parse.h) over ArduinoJson with a field filter.
#include "bewave_parse.h"

#include <ArduinoJson.h>

#include <cstdlib>

namespace bewave_map
{
namespace
{

// Fields read from every message (alarm.md 6.3).
constexpr const char *kCommonFields[] = {"name",    "type",        "sn",     "violation",      "input_state",
                                         "on_off",  "arming_status", "alarm_status", "battery", "signal",
                                         "temperature", "alarm_detected", "fw_version", "mac"};
// Extra profile fields shown on the page (alarm.md 2.2, 3.6).
constexpr const char *kProfileFields[] = {"is_default", "entry_time", "exit_time", "exit_time_counting",
                                          "arm_with_bypasses"};

// Builds the ArduinoJson filter for `kind`.
void build_filter(TopicKind kind, JsonDocument &filter)
{
  for (const char *f : kCommonFields)
  {
    filter[f] = true;
  }
  if (kind == TopicKind::Profile)
  {
    for (const char *f : kProfileFields)
    {
      filter[f] = true;
    }
  }
}

// Reads a 0/1 or false/true field.
Bit read_bit(JsonVariantConst v)
{
  if (v.isNull())
  {
    return Bit::Absent;
  }
  if (v.is<bool>())
  {
    return v.as<bool>() ? Bit::On : Bit::Off;
  }
  if (v.is<long long>())
  {
    const long long n = v.as<long long>();
    if (n == 0 || n == 1)
    {
      return n == 1 ? Bit::On : Bit::Off;
    }
  }
  return Bit::Unknown;
}

// Reads a string field; absent or other type → nullopt.
std::optional<std::string> read_text(JsonVariantConst v)
{
  if (!v.is<const char *>())
  {
    return std::nullopt;
  }
  return std::string(v.as<const char *>());
}

// Reads an integer field (bools as 0/1); absent or other type → nullopt.
std::optional<std::int32_t> read_int(JsonVariantConst v)
{
  if (v.is<bool>())
  {
    return v.as<bool>() ? 1 : 0;
  }
  if (v.is<std::int32_t>())
  {
    return v.as<std::int32_t>();
  }
  return std::nullopt;
}

// Reads a number or numeric text (the hub sends e.g. voltages as text); otherwise nullopt.
std::optional<float> read_float(JsonVariantConst v)
{
  if (v.is<float>())
  {
    return v.as<float>();
  }
  if (v.is<const char *>())
  {
    const char *s = v.as<const char *>();
    char *end = nullptr;
    const float f = std::strtof(s, &end);
    if (end != s && *end == '\0')
    {
      return f;
    }
  }
  return std::nullopt;
}

// Copies the common fields of `o` into `out`.
void read_common(JsonObjectConst o, Record &out)
{
  out.name = read_text(o["name"]);
  out.type = read_text(o["type"]);
  out.violation = read_bit(o["violation"]);
  out.input_state = read_text(o["input_state"]);
  out.on_off = read_bit(o["on_off"]);
  out.arming_status = read_text(o["arming_status"]);
  out.alarm_status = read_text(o["alarm_status"]);
  out.battery = read_int(o["battery"]);
  out.signal = read_int(o["signal"]);
  out.temperature = read_float(o["temperature"]);
  out.alarm_detected = read_int(o["alarm_detected"]);
  out.fw_version = read_text(o["fw_version"]);
  out.mac = read_text(o["mac"]);
}

// Copies the profile fields of `o` into `out`.
void read_profile(JsonObjectConst o, Record &out)
{
  out.is_default = read_int(o["is_default"]);
  out.entry_time = read_int(o["entry_time"]);
  out.exit_time = read_int(o["exit_time"]);
  out.exit_time_counting = read_int(o["exit_time_counting"]);
  out.arm_with_bypasses = read_int(o["arm_with_bypasses"]);
}

// True for JSON whitespace.
bool is_ws(char c)
{
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

} // namespace

// Scans the payload text for the sn key and returns its digits unchanged (see header).
std::optional<std::string> raw_sn(std::string_view p)
{
  constexpr std::string_view kKey = "\"sn\"";
  for (std::size_t at = p.find(kKey); at != std::string_view::npos; at = p.find(kKey, at + 1))
  {
    std::size_t i = at + kKey.size();
    while (i < p.size() && is_ws(p[i]))
    {
      ++i;
    }
    if (i >= p.size() || p[i] != ':')
    {
      continue; // "sn" inside a value, not a key
    }
    ++i;
    while (i < p.size() && is_ws(p[i]))
    {
      ++i;
    }
    const bool quoted = i < p.size() && p[i] == '"';
    i += quoted ? 1 : 0;
    const std::size_t start = i;
    while (i < p.size() && p[i] >= '0' && p[i] <= '9')
    {
      ++i;
    }
    if (i == start || (quoted && (i >= p.size() || p[i] != '"')))
    {
      return std::nullopt;
    }
    return std::string(p.substr(start, i - start));
  }
  return std::nullopt;
}

// Parses one payload with the field filter; Empty / Malformed / Ok as in the header.
ParseResult parse(TopicKind kind, std::string_view payload, Record &out)
{
  out = Record{};
  if (payload.empty())
  {
    return ParseResult::Empty;
  }
  JsonDocument filter;
  build_filter(kind, filter);
  JsonDocument doc;
  const DeserializationError err =
      deserializeJson(doc, payload.data(), payload.size(), DeserializationOption::Filter(filter));
  if (err || !doc.is<JsonObjectConst>())
  {
    return ParseResult::Malformed;
  }
  const JsonObjectConst o = doc.as<JsonObjectConst>();
  read_common(o, out);
  if (kind == TopicKind::Profile)
  {
    read_profile(o, out);
  }
  if (!o["sn"].isNull())
  {
    out.sn = raw_sn(payload);
  }
  return ParseResult::Ok;
}

} // namespace bewave_map
