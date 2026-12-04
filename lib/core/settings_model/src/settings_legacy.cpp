// Settings names of firmware up to 0.9.x renamed in 0.10.0 (op. 2026-11-05: the trademark word leaves the image):
// the one place that still knows the old names, so a stored record and a backup of an older firmware keep their
// values (updates keep user data).  Part of the settings model library (settings_model.h rename_legacy_names()).
//
// Only pure functions: call from any task.

#include "settings_model.h"
#include "settings_keys.h"

#include <cstdio>
#include <cstring>
#include <strings.h>

namespace settings
{
namespace
{

// Old key and its new name.
struct KeyRename
{
  const char *old_key;
  const char *new_key;
};

// Keys of the CLU field group renamed in 0.10.0 (old names as firmware up to 0.9.x stored them).
constexpr KeyRename kRenamedKeys[] = {
    {"grenton_sn", kCluSnKey},
    {"grenton_pass", kCluPassKey},
    {"grenton_identity", kCluIdentityKey},
};

// Address mode value of firmware up to 0.9.x, now kIpModeClu.
constexpr char kOldIpModeClu[] = "grenton";

// Moves the value of `r.old_key` to `r.new_key` unless the new key is already there; removes the old key.  True when
// the old key held a value (a null one counts as absent).
bool rename_key(JsonObject doc, const KeyRename &r)
{
  if (doc[r.old_key].isNull())
  {
    return false;
  }
  if (doc[r.new_key].isNull())
  {
    doc[r.new_key] = doc[r.old_key];
  }
  doc.remove(r.old_key);
  return true;
}

} // namespace

// See settings_model.h.
bool rename_legacy_names(JsonObject doc)
{
  if (doc.isNull())
  {
    return false;
  }
  bool changed = false;
  for (const KeyRename &r : kRenamedKeys)
  {
    changed = rename_key(doc, r) || changed;
  }
  const char *mode = doc[kIpModeKey].as<const char *>();
  if (mode != nullptr && std::strcmp(mode, kOldIpModeClu) == 0)
  {
    doc[kIpModeKey] = kIpModeClu;
    changed = true;
  }
  return changed;
}

// Old and new product name of the hostname migration (Z-934, op. 2026-11-06, D3 B).
constexpr const char *kOldHostBase = "panel";
constexpr const char *kNewHostBase = "openclu";

// See settings_model.h.
HostnameMigration migrate_product_hostname(const char *in, char *out, size_t cap)
{
  const size_t base_len = std::strlen(kOldHostBase);
  if (in == nullptr || strncasecmp(in, kOldHostBase, base_len) != 0)
  {
    return HostnameMigration::None;
  }
  const char *rest = in + base_len;
  if (rest[0] != '\0' && rest[0] != '-')
  {
    return HostnameMigration::None;
  }
  const size_t len = std::strlen(kNewHostBase) + std::strlen(rest);
  if (out == nullptr || len > kHostnameMax || len >= cap)
  {
    return HostnameMigration::Kept;
  }
  char name[kHostnameMax + 1];
  std::snprintf(name, sizeof(name), "%s%s", kNewHostBase, rest);
  if (!hostname_valid(name))
  {
    return HostnameMigration::Kept;
  }
  std::memcpy(out, name, len + 1);
  return HostnameMigration::Renamed;
}

// See settings_model.h.
HostnameMigration migrate_stored_hostname(JsonObject doc, char *old_out, size_t old_cap)
{
  const char *host = doc.isNull() ? nullptr : doc[kHostnameKey].as<const char *>();
  char renamed[kHostnameMax + 1];
  const HostnameMigration m = migrate_product_hostname(host, renamed, sizeof(renamed));
  if (m != HostnameMigration::None && old_out != nullptr && old_cap > 0)
  {
    std::snprintf(old_out, old_cap, "%s", host);
  }
  if (m == HostnameMigration::Renamed)
  {
    doc[kHostnameKey] = static_cast<const char *>(renamed);
  }
  return m;
}

// Default hostname "openclu-<last MAC byte>" (contract in settings_model.h).
void default_hostname(uint8_t mac_last, char *out, size_t cap)
{
  std::snprintf(out, cap, "%s-%02x", kNewHostBase, static_cast<unsigned>(mac_last));
}

// Default hostname of this board, or the plain default without a MAC (contract in settings_model.h).
void board_hostname(bool mac_read, uint8_t mac_last, char *out, size_t cap)
{
  if (mac_read)
  {
    default_hostname(mac_last, out, cap);
    return;
  }
  std::snprintf(out, cap, "%s", kNewHostBase);
}

// One-time move of the shared default "openclu" to the board's own name (contract in settings_model.h).
bool move_default_hostname(JsonObject doc, const char *new_name)
{
  const char *host = doc.isNull() ? nullptr : doc[kHostnameKey].as<const char *>();
  // A new name equal to the shared default (MAC not read, board_hostname()) moves nothing: retried at the next start.
  if (host == nullptr || new_name == nullptr || strcasecmp(host, kNewHostBase) != 0 ||
      strcasecmp(new_name, kNewHostBase) == 0)
  {
    return false;
  }
  doc[kHostnameKey] = new_name;
  return true;
}

} // namespace settings
