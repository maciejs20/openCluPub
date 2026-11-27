#pragma once

// Admin password fields of the settings model (Z-915, lib/core/settings_model): the JSON form of the stored PBKDF2
// hash, the store backend decision of web::auth_backend() (src/web/auth_store.cpp), the migration test of a clear
// password stored by firmware up to 0.10.x, and the backup restore decision of POST /api/config (op. 2026-11-06,
// Z-915 decision 2).  Pure functions, no state: any task.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

#include "settings_model.h"
#include "web_session.h"

namespace settings
{

// Member the backup writes so a restore is told apart from a form save (only a backup may carry the password).
inline constexpr char kBackupFormatKey[] = "backup_format";
constexpr uint8_t kBackupFormat = 1;
// Refusal of a password field outside a restore (user text, Polish): the change goes through POST /api/password.
inline constexpr char kPasswordNotHereText[] = "hasło zmienia się w Ustawienia → Dostęp";

// Reads `{"iterations": n, "salt": "<32 hex>", "hash": "<64 hex>"}` into `out`: false (out unchanged) when it is not
// an object, iterations is below web_session::kIterations or not an integer, or a hex text has another length or a
// non-hex character.
bool admin_hash_from_json(JsonVariantConst v, web_session::StoredHash &out);
// Writes the object read by admin_hash_from_json() into `out` (lower-case hex).
void admin_hash_to_json(const web_session::StoredHash &hash, JsonObject out);

// True when an admin password exists: a hash, or a clear password of firmware up to 0.10.x not yet migrated.
bool admin_password_set(const Settings &s);
// True when the stored clear password still waits for its migration to a hash (legacy set, no hash).
bool needs_password_migration(const Settings &s);
// Stores `hash` and clears the legacy clear password.
void set_admin_hash(Settings &s, const web_session::StoredHash &hash);
// True when `rep` lists "admin_hash": the stored hash was malformed and fell back to none at start.
bool admin_hash_reset(const ReplacedFields &rep);

// The read of web::auth_backend() over the settings: Failed while the store is not trusted (`trusted` false: an
// unreadable or skipped record, or a reset admin_hash) or a legacy clear password waits for its migration (fail
// closed: never the setup state); NotFound when no hash is set; else Ok with the hash in `out` and its size in `size`.
web_session::StoreRead admin_hash_read(const Settings &s, bool trusted, web_session::StoredHash &out, size_t &size);

// What a POST /api/config body does with the admin password.
enum class PasswordRestore : uint8_t
{
  None,        // no password field (an empty "admin_pass" counts as none): the password stays
  Hash,        // a backup with a valid "admin_hash": store `hash`
  Clear,       // a backup of firmware up to 0.10.x with a clear "admin_pass": hash `clear`, then store it
  NotBackup,   // a password field in a body without kBackupFormatKey: 400 kPasswordNotHereText, field admin_pass
  InvalidHash, // a backup whose "admin_hash" is malformed: 400, field admin_hash
};

// Decision of a body; `clear` points into `body` (valid while it lives).
struct PasswordRestorePlan
{
  PasswordRestore kind = PasswordRestore::None;
  web_session::StoredHash hash{};
  const char *clear = nullptr;
};

// Decides what `body` does with the password: no field → None; a field outside a backup → NotBackup; in a backup
// "admin_hash" wins over "admin_pass" (valid → Hash, else InvalidHash), then a non-empty text "admin_pass" → Clear;
// a non-text "admin_pass" → NotBackup (the same refusal, field admin_pass).
PasswordRestorePlan plan_password_restore(JsonObjectConst body);
// Optional parts of a backup body the image restores besides the settings (B1): "plugins" only with the CLU
// emulation, "gate_alarm_map" only in the gatealarm image; both together in a gatealarm backup (which has clu on).
struct RestoreParts
{
  bool plugins = false;
  bool gate_map = false;
};

// Which optional parts of `body` this image (`clu`, `gate_alarm`) restores: a part counts when its key is present
// and not null.
RestoreParts plan_restore_parts(JsonObjectConst body, bool clu, bool gate_alarm);
// Removes the password fields and kBackupFormatKey from `body`, so the settings save never sees them.
void strip_password_fields(JsonObject body);

} // namespace settings
