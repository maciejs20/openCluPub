// Implementation of the GATE ALARM web request checks (bewave_request.h).
#include "bewave_request.h"

#include "bewave_table.h"

#include <cstring>

namespace bewave_map
{
namespace
{

// Number range of a forget kind.
void nr_range(ForgetKind k, std::int64_t &lo, std::int64_t &hi)
{
  switch (k)
  {
  case ForgetKind::Zone:
    lo = kZoneNrFirst;
    hi = kZoneNrLast;
    return;
  case ForgetKind::Scene:
    lo = kSceneNrFirst;
    hi = kSceneNrLast;
    return;
  case ForgetKind::Device:
    break;
  }
  lo = 1;
  hi = 65535;
}

} // namespace

// Kind first, then the number in its range.
RequestCheck check_forget(JsonVariantConst body, ForgetRequest &out)
{
  const char *kind = body["kind"].is<const char *>() ? body["kind"].as<const char *>() : nullptr;
  if (kind == nullptr)
  {
    return RequestCheck::BadKind;
  }
  if (std::strcmp(kind, "zone") == 0)
  {
    out.kind = ForgetKind::Zone;
  }
  else if (std::strcmp(kind, "scene") == 0)
  {
    out.kind = ForgetKind::Scene;
  }
  else if (std::strcmp(kind, "device") == 0)
  {
    out.kind = ForgetKind::Device;
  }
  else
  {
    return RequestCheck::BadKind;
  }
  JsonVariantConst nr = body["nr"];
  if (!nr.is<std::int64_t>())
  {
    return RequestCheck::BadNr;
  }
  std::int64_t lo = 0;
  std::int64_t hi = 0;
  nr_range(out.kind, lo, hi);
  const std::int64_t v = nr.as<std::int64_t>();
  if (v < lo || v > hi)
  {
    return RequestCheck::BadNr;
  }
  out.nr = static_cast<std::uint16_t>(v);
  return RequestCheck::Ok;
}

// A non-empty text that fits the request slot.
RequestCheck check_hub(JsonVariantConst body, std::string_view &mac)
{
  if (!body["mac"].is<const char *>())
  {
    return RequestCheck::BadMac;
  }
  const std::string_view m = body["mac"].as<const char *>();
  if (m.empty() || m.size() > kHubMacMax)
  {
    return RequestCheck::BadMac;
  }
  mac = m;
  return RequestCheck::Ok;
}

} // namespace bewave_map
