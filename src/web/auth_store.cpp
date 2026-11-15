// openClu's password store of the shared login (see web/auth_store.h, Z-915): the HashBackend over config_store, the
// empty auth_extra() and the start migration of a clear admin password.  Backend calls: httpd task (the shared
// HashStore); migration: setup().

#include "web/auth_store.h"

#include "core/config_store.h"
#include "core/log.h"
#include "core/psram.h"
#include "settings_admin.h"
#include "web/auth.h"

namespace web
{

namespace
{

constexpr const char *kTag = "auth";

// HashBackend read: the stored hash from a settings copy in a heap block (no Settings on the httpd stack); Failed
// without memory, while the store is not trusted or a legacy password waits for its migration (settings_admin.h).
web_session::StoreRead read_hash(void *, web_session::StoredHash &out, size_t &size)
{
  const psram::Array<settings::Settings> s = config_store::copy();
  if (!s)
  {
    return web_session::StoreRead::Failed;
  }
  return settings::admin_hash_read(s[0], config_store::admin_store_trusted(), out, size);
}

// HashBackend write: the hash into the settings record (legacy cleared, persisted); false when the store refuses.
bool write_hash(void *, const web_session::StoredHash &hash)
{
  return config_store::set_admin_hash(hash);
}

} // namespace

// See web/auth.h: the settings record is the store.
web_session::HashBackend auth_backend()
{
  return web_session::HashBackend{read_hash, write_hash, nullptr};
}

// See web/auth.h: openClu adds no field to GET /api/auth.
void auth_extra(JsonDocument &)
{
}

// See web/auth_store.h.
void migrate_admin_password()
{
  const psram::Array<settings::Settings> s = config_store::copy();
  if (!s || !settings::needs_password_migration(s[0]))
  {
    return;
  }
  web_session::StoredHash hash;
  if (!hash_stored_password(s[0].legacy_admin_pass, hash))
  {
    LOGE(kTag, "admin password migration failed: hashing refused, retried at next boot");
    return;
  }
  if (!config_store::set_admin_hash(hash))
  {
    LOGE(kTag, "admin password migration failed: not stored, retried at next boot");
    return;
  }
  LOGI(kTag, "admin password migrated to a hash");
}

} // namespace web
