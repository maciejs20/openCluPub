// startupPortal fields of the settings model (portal_enabled, portal_url, portal_token): JSON read, check and output.
// An optional field group (portal_group()): linked only where the build passes FieldSet::portal, i.e. with the
// compile-time switch PLATFORM_STARTUP_PORTAL (G6, Z-932); the URL and token rules come from lib/net/net_portal_reg.
// Pure functions: any task.

#include "settings_internal.h"

#include <cstring>

#include "settings_keys.h"

namespace settings
{

using detail::read_bool;
using detail::read_str;

namespace
{

// Reads the portal fields; an empty portal_token keeps the stored one, portal_reg::kTokenRemove removes it.
ValidationResult read_portal(JsonObjectConst in, Settings &s)
{
  ValidationResult r;
  if (!(r = read_bool(in, kPortalEnabledKey, s.portal_enabled)).ok() ||
      !(r = read_str(in, kPortalUrlKey, s.portal_url)).ok() ||
      !(r = read_str(in, kPortalTokenKey, s.portal_token, /*empty_means_unchanged=*/true)).ok())
  {
    return r;
  }
  if (std::strcmp(s.portal_token, portal_reg::kTokenRemove) == 0)
  {
    s.portal_token[0] = '\0';
  }
  return {};
}

// URL: empty (discovery) or "http://host[:port][/]"; token: empty or 1-64 characters 0x21-0x7E.
ValidationResult validate_portal(const Settings &s)
{
  if (!portal_reg::url_setting_valid(s.portal_url))
  {
    return {Error::PortalUrlInvalid, kPortalUrlKey};
  }
  if (!portal_reg::token_setting_valid(s.portal_token))
  {
    return {Error::PortalTokenInvalid, kPortalTokenKey};
  }
  return {};
}

// Writes the portal fields; the token itself only for NVS and the backup.
void portal_to_json(const Settings &s, JsonObject out, Secrets secrets)
{
  out[kPortalEnabledKey] = s.portal_enabled;
  out[kPortalUrlKey] = static_cast<const char *>(s.portal_url);
  if (secrets == Secrets::Include)
  {
    out[kPortalTokenKey] = static_cast<const char *>(s.portal_token);
  }
  else
  {
    out["portal_token_set"] = s.portal_token[0] != '\0';
  }
}

} // namespace

// The portal group: read, check and output; no migration of old keys.
const GroupOps &portal_group()
{
  static constexpr GroupOps kOps{ read_portal, validate_portal, portal_to_json, nullptr };
  return kOps;
}

} // namespace settings
