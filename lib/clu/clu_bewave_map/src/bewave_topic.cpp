// Implementation of the beWave topic classification and command topic builders (bewave_topic.h).
#include "bewave_topic.h"

#include <cstdio>

namespace bewave_map
{
namespace
{

constexpr std::string_view kTx = "/tx";
constexpr std::string_view kSystem = "system";
constexpr std::string_view kDevices = "devices/";
constexpr std::string_view kAlarms = "alarms/";
constexpr std::string_view kScenes = "scenes/";

// Parses a decimal device id 1-65535 without sign or leading garbage; returns 0 when invalid.
std::uint16_t parse_id(std::string_view s)
{
  if (s.empty() || s.size() > 5)
  {
    return 0;
  }
  std::uint32_t v = 0;
  for (const char c : s)
  {
    if (c < '0' || c > '9')
    {
      return 0;
    }
    v = v * 10 + static_cast<std::uint32_t>(c - '0');
  }
  return (v >= 1 && v <= kMaxDeviceId) ? static_cast<std::uint16_t>(v) : 0;
}

// Classifies the part between `<P>/` and `/tx`.
TopicKind classify_body(std::string_view body, TopicRef &out)
{
  if (body == kSystem)
  {
    return TopicKind::System;
  }
  if (body.starts_with(kDevices))
  {
    out.id = parse_id(body.substr(kDevices.size()));
    return out.id != 0 ? TopicKind::Device : TopicKind::Invalid;
  }
  if (body.starts_with(kAlarms) && body.size() > kAlarms.size())
  {
    out.name = body.substr(kAlarms.size());
    return TopicKind::Profile;
  }
  if (body.starts_with(kScenes) && body.size() > kScenes.size())
  {
    out.name = body.substr(kScenes.size());
    return TopicKind::Scene;
  }
  return TopicKind::Other;
}

} // namespace

// Checks `<P>/…/tx` and classifies the middle part.
TopicKind classify(std::string_view topic, std::string_view pub_prefix, TopicRef &out)
{
  out = TopicRef{};
  if (pub_prefix.empty() || !topic.starts_with(pub_prefix) || topic.size() <= pub_prefix.size() ||
      topic[pub_prefix.size()] != '/' || !topic.ends_with(kTx))
  {
    return TopicKind::Other;
  }
  const std::size_t start = pub_prefix.size() + 1;
  if (topic.size() < start + kTx.size())
  {
    return TopicKind::Other;
  }
  return classify_body(topic.substr(start, topic.size() - start - kTx.size()), out);
}

// MQTT forbids wildcards in publish topics.
bool publishable(std::string_view name)
{
  return name.find_first_of("+#") == std::string_view::npos;
}

// Formats the rx topic of the kind; refuses when it does not fit.
bool command_topic(TopicKind kind, std::string_view sub_prefix, std::uint16_t id, std::string_view name, char *out,
                   std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  out[0] = '\0';
  if (sub_prefix.empty())
  {
    return false;
  }
  int n = -1;
  const int pl = static_cast<int>(sub_prefix.size());
  const int nl = static_cast<int>(name.size());
  switch (kind)
  {
  case TopicKind::Device:
    n = (id == 0) ? -1 : std::snprintf(out, cap, "%.*s/devices/%u/rx", pl, sub_prefix.data(), id);
    break;
  case TopicKind::Profile:
    n = std::snprintf(out, cap, "%.*s/alarms/%.*s/rx", pl, sub_prefix.data(), nl, name.data());
    break;
  case TopicKind::Scene:
    n = std::snprintf(out, cap, "%.*s/scenes/%.*s/rx", pl, sub_prefix.data(), nl, name.data());
    break;
  default:
    break;
  }
  if (n < 0 || static_cast<std::size_t>(n) >= cap)
  {
    out[0] = '\0';
    return false;
  }
  return true;
}

} // namespace bewave_map
