// Settings routes of the web API (docs/api.md):
// GET  /api/config         – settings without passwords (flags *_set instead); the Grenton Secret Key only with
//                            a session (WB-2); `limits.config_body` = the largest POST body
// POST /api/config         – partial change (JSON), login required.  Restoring a backup = POST of its content
//                            (marked by "backup_format"): its "admin_hash", or the clear "admin_pass" of an old
//                            backup, replaces the admin password (Z-915); outside a backup a password field is
//                            refused (the change goes through POST /api/password).  Its "plugins" part restores the
//                            plugin files (left out by an image without the CLU emulation, which has no plugins).
// GET  /api/config/backup  – backup with secrets (the admin password only as its hash) and the plugin files
//                            (download; the plugin files only with the CLU emulation), login required
// POST /api/config/reset   - factory settings + restart, login required
// GET  /api/wifi/scan      - last scan result (one entry per SSID) for the Wi-Fi form
// POST /api/wifi/scan      - starts a scan; everyday operation (no session, CSRF check)

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/supervisor.h"
#include "net/net.h"
#include "wifi_scan_list.h"
#include "settings_admin.h"
#include "web/auth.h"
#include "web/http_util.h"
#include "web/json_reply.h"
#include "web/routes.h"
#include "core/psram.h"
#include "web/plugin_backup.h"

#include <new>

#include <esp_mac.h>

#include <cstdio>

namespace web
{

namespace
{

constexpr const char *kTag = "api";

// Default Grenton SN as the grenton task makes it: the last 4 bytes of the STA MAC, bit 31 = 0.
uint32_t sn_from_sta_mac()
{
  uint8_t mac[6] = {};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  uint32_t sn = (static_cast<uint32_t>(mac[2]) << 24) | (static_cast<uint32_t>(mac[3]) << 16) |
                (static_cast<uint32_t>(mac[4]) << 8) | mac[5];
  sn &= 0x7fffffffu;
  return sn == 0 ? 1u : sn;
}

// GET /api/config: settings without secrets; the default SN when none is set; the board's POST body limit.
esp_err_t handle_get(httpd_req_t *req)
{
  JsonDocument doc(psram::json());
  const settings::Settings cfg = config_store::get();
  settings::to_json<config_store::kFields>(cfg, doc.to<JsonObject>(), settings::Secrets::Omit);
  // The Secret Key is entered in OM, so the settings page shows it – but only to a logged-in user (operator
  // 2026-10-17); others get clu_pass_set.  Without an admin password nobody is logged in.
  if (config_store::kFields.clu && has_session(req))
  {
    doc["clu_pass"] = static_cast<const char *>(cfg.grenton_pass);
  }
  // A board fact, not a setting: the page checks a backup against it before a restore (POST ignores unknown keys).
  doc["limits"]["config_body"] = static_cast<uint32_t>(cfg::kHttpMaxConfigBody);
  if (config_store::kFields.clu && cfg.grenton_sn == 0)
  {
    doc["clu_sn"] = sn_from_sta_mac();
  }
  return send_json(req, 200, doc);
}

// Answers a refused settings update `r` (invalid field, busy, storage error) with the result of the send in `sent` and
// returns true; false for Ok (nothing sent).
bool send_update_error(httpd_req_t *req, const config_store::UpdateResult &r, esp_err_t &sent)
{
  switch (r.status)
  {
  case config_store::UpdateResult::Status::Ok:
    return false;
  case config_store::UpdateResult::Status::Invalid:
    sent = send_error(req, 400, settings::error_message(r.validation.error), r.validation.field);
    return true;
  case config_store::UpdateResult::Status::Busy:
    sent = send_error(req, 503, "ustawienia zajęte, spróbuj ponownie");
    return true;
  case config_store::UpdateResult::Status::StorageError:
    sent = send_error(req, 500, "zapis w pamięci nieudany – ustawienia bez zmian");
    return true;
  }
  return false;
}

// Applies the password of a backup restore (Z-915 decision 2): a backup hash as it is, an old backup's clear
// password hashed without the password rule under the watchdog guard; both through replace_password_hash() (other
// sessions end, this reply gets a new cookie).  Returns nullptr, or the Polish refusal text.  httpd task.
const char *restore_password(httpd_req_t *req, const settings::PasswordRestorePlan &plan)
{
  web_session::StoredHash hash = plan.hash;
  if (plan.kind == settings::PasswordRestore::Clear)
  {
    supervisor::WdtRequestGuard wdt("http_auth");
    if (!hash_stored_password(plan.clear, hash))
    {
      return "hasło z kopii nie zostało zapisane";
    }
  }
  return replace_password_hash(req, hash) ? nullptr : "hasło z kopii nie zostało zapisane";
}

// Stores the settings of `in` and, with `restore` (a checked plugin part of a backup, CLU emulation only), writes the
// plugin files after them, and the password of a backup (`password`, None for a form save); answers the request.  A
// change of the board function modes restarts the panel (RestartReason::BoardFunction) after the answer.  httpd task.
esp_err_t post_settings(httpd_req_t *req, const JsonDocument &in, const PluginRestore *restore,
                        const settings::PasswordRestorePlan &password)
{
  const config_store::UpdateResult r = config_store::update_web(in.as<JsonObjectConst>());
  esp_err_t refused = ESP_OK;
  if (send_update_error(req, r, refused))
  {
    return refused;
  }
  if (password.kind != settings::PasswordRestore::None)
  {
    const char *err = restore_password(req, password);
    if (err != nullptr)
    {
      char text[96] = {};
      std::snprintf(text, sizeof text, "ustawienia przywrócone, %s", err);
      return send_error(req, 500, text, "admin_pass");
    }
  }
  bool restart = false;
  JsonDocument out(psram::json());
  out["ok"] = true;
  out["changed"] = r.changed;
  out["network_restart"] = (r.changed & config_store::kChangedNetwork) != 0;
  if constexpr (board::kFeatures.clu)
  {
    if (restore != nullptr)
    {
      supervisor::WdtRequestGuard wdt("http_restore");
      const char *err = plugin_restore_write(*restore, wdt, restart);
      if (err != nullptr)
      {
        char text[96] = {};
        std::snprintf(text, sizeof text, "ustawienia przywrócone, pliki wtyczek nie: %s", err);
        return send_error(req, 500, text);
      }
      out["plugins_changed"] = restore->any_changed();
      out["restart_required"] = restart;
    }
  }
  const esp_err_t sent = send_json(req, 200, out);
  if (restart)
  {
    supervisor::restart_later(supervisor::RestartReason::BoardFunction, cfg::kRestartDelayAfterResponseMs);
  }
  return sent;
}

// A backup restore with its "plugins" part (CLU emulation only): the part (about 400 B, PSRAM) is checked before
// anything is stored (a file of another board rejects the whole restore), then post_settings() stores the settings and
// writes the plugin files.  httpd task.
esp_err_t post_with_plugins(httpd_req_t *req, const JsonDocument &in, const settings::PasswordRestorePlan &password)
{
  psram::Array<PluginRestore> restore = psram::make_array<PluginRestore>(1);
  if (!restore)
  {
    return send_error(req, 500, "brak pamięci");
  }
  new (&restore[0]) PluginRestore();
  char field[64] = {};
  const char *err = plugin_restore_check(in["plugins"], restore[0], field, sizeof field);
  if (err != nullptr)
  {
    return send_error(req, 400, err, field);
  }
  return post_settings(req, in, &restore[0], password);
}

// POST /api/config (auth): partial settings change or a backup restore.  The "plugins" part of a backup is restored
// only by an image with the CLU emulation (post_with_plugins); an image without it has no plugins and leaves that
// part out (the settings are restored as on every board, G6).
esp_err_t handle_post(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  JsonDocument in(psram::json());
  if (!read_json(req, in, cfg::kHttpMaxConfigBody))
  {
    return ESP_OK;
  }
  // The password: only a backup carries it (Z-915 decision 2); checked before anything is stored.
  const settings::PasswordRestorePlan password = settings::plan_password_restore(in.as<JsonObjectConst>());
  if (password.kind == settings::PasswordRestore::NotBackup)
  {
    return send_error(req, 400, settings::kPasswordNotHereText, "admin_pass");
  }
  if (password.kind == settings::PasswordRestore::InvalidHash)
  {
    return send_error(req, 400, settings::error_message(settings::Error::AdminHashInvalid), "admin_hash");
  }
  // `password.clear` points into `in`: the copy keeps the clear text of an old backup while its field is removed.
  char clear[settings::kAdminPassMax + 1] = {};
  settings::PasswordRestorePlan plan = password;
  if (plan.kind == settings::PasswordRestore::Clear)
  {
    std::snprintf(clear, sizeof clear, "%s", plan.clear);
    plan.clear = clear;
  }
  settings::strip_password_fields(in.as<JsonObject>());
  // A backup of firmware up to 0.9.x carries the settings names renamed in 0.10.0 (op. 2026-11-05).
  settings::rename_legacy_names(in.as<JsonObject>());
  if constexpr (board::kFeatures.clu)
  {
    if (!in["plugins"].isNull())
    {
      return post_with_plugins(req, in, plan);
    }
  }
  return post_settings(req, in, nullptr, plan);
}

// The settings with secrets as the first section of the backup; its own frame holds the Settings copy.
[[gnu::noinline]] void put_backup_settings(JsonReply &r)
{
  JsonObject o = r.doc().to<JsonObject>();
  settings::to_json<config_store::kFields>(config_store::get(), o, settings::Secrets::Include);
  // The stored record keeps a not yet migrated clear password; the backup carries only the hash (Z-915).
  o.remove("admin_pass");
  // Marks the body as a backup: only a backup restore may carry the admin password (Z-915 decision 2).
  o[settings::kBackupFormatKey] = settings::kBackupFormat;
  r.put();
}

// GET /api/config/backup (auth): settings with secrets plus the plugin files, as a download, streamed in sections
// (Z-743).
esp_err_t handle_backup(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  // The header goes out with the first part of the reply, so it is set before anything is written.
  httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"openclu-config.json\"");
  JsonReply r(req, 200);
  put_backup_settings(r);
  // The plugin files only with the CLU emulation (its plugin host).
  if constexpr (board::kFeatures.clu)
  {
    plugin_backup_write(r);
  }
  LOGI(kTag, "settings backup downloaded");
  return r.finish();
}

// POST /api/config/reset (auth): factory settings, then a restart after the answer.
esp_err_t handle_reset(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  if (!config_store::reset_to_defaults())
  {
    return send_error(req, 500, "przywrócenie ustawień nieudane");
  }
  JsonDocument out(psram::json());
  out["ok"] = true;
  send_json(req, 200, out);
  supervisor::restart_later(supervisor::RestartReason::Settings, cfg::kRestartDelayAfterResponseMs);
  return ESP_OK;
}

// Wi-Fi scan handlers, a class template so they are compiled only where register_wifi_scan<true> uses them (a board
// without Wi-Fi builds none of them, G6).  httpd task.
template <bool kOn> struct WifiScan
{
  // Sends the cached scan result; `scanning` overrides the snapshot flag right after a request.
  static esp_err_t send_scan(httpd_req_t *req, const net::ScanResult &r, bool scanning)
  {
    JsonDocument doc(psram::json());
    doc["scanning"] = scanning;
    doc["failed"] = r.failed;
    if (r.age_ms != UINT32_MAX)
    {
      doc["age_s"] = r.age_ms / 1000;
    }
    else
    {
      doc["age_s"] = nullptr;
    }
    JsonArray list = doc["networks"].to<JsonArray>();
    for (size_t i = 0; i < r.count; ++i)
    {
      const wifiscan::Network &n = r.networks[i];
      JsonObject o = list.add<JsonObject>();
      o["ssid"] = static_cast<const char *>(n.ssid);
      o["rssi"] = n.rssi;
      o["bars"] = wifiscan::signal_bars(n.rssi);
      o["secure"] = n.secure;
    }
    return send_json(req, 200, doc);
  }

  // GET /api/wifi/scan: no login; only reads the cached result (the page polls while "scanning").
  static esp_err_t handle_wifi_scan_get(httpd_req_t *req)
  {
    const net::ScanResult r = net::scan_result();
    return send_scan(req, r, r.scanning);
  }

  // POST /api/wifi/scan[?refresh=1]: everyday operation (no session, but the CSRF check), because a scan switches
  // channels and breaks AP clients for about 2 s.  Starts a scan when the result is older than
  // kWifiScanMaxAgeMs or with ?refresh=1 (net rate-limits it by kWifiScanMinIntervalMs), then answers
  // like GET.
  static esp_err_t handle_wifi_scan_post(httpd_req_t *req)
  {
    if (!require_everyday(req))
    {
      return ESP_OK;
    }
    const net::ScanResult r = net::scan_result();
    bool scanning = r.scanning;
    if (!scanning && (r.age_ms > cfg::kWifiScanMaxAgeMs || query_flag(req, "refresh")))
    {
      net::request_scan();
      scanning = true;
    }
    return send_scan(req, r, scanning);
  }
};

// Registers /api/wifi/scan GET and POST on a board with Wi-Fi (kOn = board::kFeatures.wifi).  A template, so on a
// board without Wi-Fi neither the route table nor the scan handlers are built (G6, op. 2026-10-23); the page asks for
// the scan only where the board offers Wi-Fi (util.js).  httpd start.
template <bool kOn> void register_wifi_scan([[maybe_unused]] httpd_handle_t server)
{
  if constexpr (kOn)
  {
    static const httpd_uri_t routes[] = {
        {"/api/wifi/scan", HTTP_GET, WifiScan<kOn>::handle_wifi_scan_get, nullptr},
        {"/api/wifi/scan", HTTP_POST, WifiScan<kOn>::handle_wifi_scan_post, nullptr},
    };
    for (const httpd_uri_t &r : routes)
    {
      register_route(server, r);
    }
  }
}

} // namespace

// Registers the settings routes (before register_assets).
void register_config(httpd_handle_t server)
{
  static const httpd_uri_t routes[] = {
      {"/api/config", HTTP_GET, handle_get, nullptr},
      {"/api/config", HTTP_POST, handle_post, nullptr},
      {"/api/config/backup", HTTP_GET, handle_backup, nullptr},
      {"/api/config/reset", HTTP_POST, handle_reset, nullptr},
  };
  for (const httpd_uri_t &r : routes)
  {
    register_route(server, r);
  }
  register_wifi_scan<board::kFeatures.wifi>(server);
}

} // namespace web
