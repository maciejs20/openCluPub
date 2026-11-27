// Admin password fields of the settings model (see settings_admin.h, Z-915).  Part of lib/core/settings_model; pure
// functions, any task.

#include "settings_admin.h"

#include <cstring>

#include "settings_keys.h"
#include "text_blank.h"

namespace settings
{

namespace
{

template <size_t N>
// Decodes exactly 2*N hex digits of `v` into `out`; false for another type, length or a non-hex character.
bool read_hex(JsonVariantConst v, std::array<uint8_t, N> &out)
{
  const char *text = v.as<const char *>();
  if (text == nullptr || std::strlen(text) != 2 * N)
  {
    return false;
  }
  std::array<uint8_t, N> bytes{};
  for (size_t i = 0; i < N; ++i)
  {
    const int hi = core_text::hex_value(text[2 * i]);
    const int lo = core_text::hex_value(text[2 * i + 1]);
    if (hi < 0 || lo < 0)
    {
      return false;
    }
    bytes[i] = static_cast<uint8_t>(hi * 16 + lo);
  }
  out = bytes;
  return true;
}

template <size_t N>
// Writes `in` as lower-case hex into `text` (2*N + 1 bytes).
void write_hex(const std::array<uint8_t, N> &in, char (&text)[2 * N + 1])
{
  constexpr char kDigits[] = "0123456789abcdef";
  for (size_t i = 0; i < N; ++i)
  {
    text[2 * i] = kDigits[in[i] >> 4];
    text[2 * i + 1] = kDigits[in[i] & 0x0f];
  }
  text[2 * N] = '\0';
}

// True when `body` carries a password field ("admin_hash" of any value, or a non-empty or non-text "admin_pass").
bool has_password_field(JsonObjectConst body)
{
  if (!body[kAdminHashKey].isNull())
  {
    return true;
  }
  JsonVariantConst pass = body[kAdminPassKey];
  if (pass.isNull())
  {
    return false;
  }
  const char *text = pass.as<const char *>();
  return text == nullptr || text[0] != '\0';
}

} // namespace

// See settings_admin.h.
bool admin_hash_from_json(JsonVariantConst v, web_session::StoredHash &out)
{
  if (!v.is<JsonObjectConst>() || !v[kIterationsKey].is<uint32_t>())
  {
    return false;
  }
  web_session::StoredHash h;
  h.iterations = v[kIterationsKey].as<uint32_t>();
  if (h.iterations < web_session::kIterations || !read_hex(v[kSaltKey], h.salt) || !read_hex(v[kHashKey], h.hash))
  {
    return false;
  }
  out = h;
  return true;
}

// See settings_admin.h.
void admin_hash_to_json(const web_session::StoredHash &hash, JsonObject out)
{
  char salt[2 * web_session::kSaltBytes + 1];
  char digest[2 * web_session::kHashBytes + 1];
  write_hex(hash.salt, salt);
  write_hex(hash.hash, digest);
  out[kIterationsKey] = hash.iterations;
  // char[] copied, not referenced (ArduinoJson 7.3+ stores only the pointer of a const char[N]).
  out[kSaltKey] = static_cast<const char *>(salt);
  out[kHashKey] = static_cast<const char *>(digest);
}

// See settings_admin.h.
bool admin_password_set(const Settings &s)
{
  return s.admin_hash.iterations != 0 || s.legacy_admin_pass[0] != '\0';
}

// See settings_admin.h.
bool needs_password_migration(const Settings &s)
{
  return s.admin_hash.iterations == 0 && s.legacy_admin_pass[0] != '\0';
}

// See settings_admin.h.
void set_admin_hash(Settings &s, const web_session::StoredHash &hash)
{
  s.admin_hash = hash;
  std::memset(s.legacy_admin_pass, 0, sizeof s.legacy_admin_pass);
}

// See settings_admin.h.
bool admin_hash_reset(const ReplacedFields &rep)
{
  for (uint8_t i = 0; i < rep.count && i < kStoredFieldResetMax; ++i)
  {
    if (std::strcmp(rep.names[i], kAdminHashKey) == 0)
    {
      return true;
    }
  }
  return false;
}

// See settings_admin.h.
web_session::StoreRead admin_hash_read(const Settings &s, bool trusted, web_session::StoredHash &out, size_t &size)
{
  if (!trusted || s.legacy_admin_pass[0] != '\0')
  {
    return web_session::StoreRead::Failed;
  }
  if (s.admin_hash.iterations == 0)
  {
    return web_session::StoreRead::NotFound;
  }
  out = s.admin_hash;
  size = sizeof out;
  return web_session::StoreRead::Ok;
}

// See settings_admin.h.
PasswordRestorePlan plan_password_restore(JsonObjectConst body)
{
  PasswordRestorePlan plan;
  if (!has_password_field(body))
  {
    return plan;
  }
  if (body[kBackupFormatKey].isNull())
  {
    plan.kind = PasswordRestore::NotBackup;
    return plan;
  }
  if (!body[kAdminHashKey].isNull())
  {
    plan.kind = admin_hash_from_json(body[kAdminHashKey], plan.hash) ? PasswordRestore::Hash
                                                                    : PasswordRestore::InvalidHash;
    return plan;
  }
  plan.clear = body[kAdminPassKey].as<const char *>();
  plan.kind = plan.clear != nullptr ? PasswordRestore::Clear : PasswordRestore::NotBackup;
  return plan;
}

// See settings_admin.h.
// Each part independently: a gatealarm backup carries both.
RestoreParts plan_restore_parts(JsonObjectConst body, bool clu, bool gate_alarm)
{
  RestoreParts p;
  p.plugins = clu && !body["plugins"].isNull();
  p.gate_map = gate_alarm && !body["gate_alarm_map"].isNull();
  return p;
}

// The three keys go before the settings save.
void strip_password_fields(JsonObject body)
{
  body.remove(kAdminHashKey);
  body.remove(kAdminPassKey);
  body.remove(kBackupFormatKey);
}

} // namespace settings
