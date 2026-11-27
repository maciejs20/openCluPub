// Checks of the GATE ALARM web change requests (docs/gate-alarm/alarm.md 3.6, docs/api.md): the body of
// POST /api/gate-alarm/forget {"kind","nr"} and of POST /api/gate-alarm/hub {"mac"}. Pure functions, no state, any
// task (the httpd task calls them before posting the request to the grenton task).
#pragma once

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace bewave_map
{

// Table of a forget request.
enum class ForgetKind : std::uint8_t
{
  Device,
  Zone,
  Scene,
};

// Result of a body check; the field names the member a refusal is about.
enum class RequestCheck : std::uint8_t
{
  Ok,
  BadKind, // "kind" missing or not "zone", "scene" or "device"
  BadNr,   // "nr" missing, not an integer or outside the range of the kind
  BadMac,  // "mac" missing, empty, not text or too long
};

// A checked forget request.
struct ForgetRequest
{
  ForgetKind kind = ForgetKind::Device;
  std::uint16_t nr = 0;
};

// Longest MAC text accepted by the hub route (the request slot of the grenton task holds 31 characters).
inline constexpr std::size_t kHubMacMax = 31;

// Checks a forget body: kind "zone" with nr 1-32, "scene" with nr 201-256, "device" with nr 1-65535 (a device id,
// also above the Satel range, so an id listed as outside the range can be forgotten).
RequestCheck check_forget(JsonVariantConst body, ForgetRequest &out);

// Checks a hub body: "mac" a text of 1 to kHubMacMax bytes; `mac` points into `body` on Ok.
RequestCheck check_hub(JsonVariantConst body, std::string_view &mac);

} // namespace bewave_map
