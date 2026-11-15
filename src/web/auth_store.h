#pragma once

// openClu's password store of the shared login (espPlatform contract section 4.1, Z-915): web::auth_backend() and
// web::auth_extra() are declared in web/auth.h; this header adds the start migration of a clear admin password
// stored by firmware up to 0.10.x.  The hash lives in the settings record (config_store, NVS namespace "config").

namespace web
{

// Hashes a stored clear admin password (settings::needs_password_migration) without the password rule, so an older
// weaker password keeps working, and stores the hash through config_store (legacy cleared).  Called once by the app
// start order after config_store::init() and before the web server starts (the shared HashStore has not read the store
// yet).  Logs the result, never the password; a failure keeps the legacy password (login answers 503) and is retried
// at the next boot.  setup() only.
void migrate_admin_password();

} // namespace web
