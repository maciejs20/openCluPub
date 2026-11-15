// Forgetting the project (docs/grenton.md 5.4, POST /api/grenton/forget): the panel returns to the
// factory phase as if it had never been added to an OM project.  Runs in the grenton task when the
// web page requested it (grenton::request(Request::Forget)).

#include "grenton/internal/runtime.h"

#include <ArduinoJson.h>

#include "core/config_store.h"
#include "core/log.h"
#include "core/psram.h"
#include "grenton/engine.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";

// Clears the address OM gave the panel (om_ip_*); the "clu" address mode then works as DHCP until
// OM sends req_set_clu_ip again (D-06).  Returns false when the settings refused the change.
bool clear_om_address()
{
  const settings::Settings cfg = config_store::get();
  if (cfg.om_ip_addr[0] == '\0' && cfg.om_ip_mask[0] == '\0')
  {
    return true;
  }
  JsonDocument patch(psram::json());
  patch["om_ip_addr"] = "";
  patch["om_ip_mask"] = "";
  patch["om_ip_gw"] = "";
  patch["om_ip_dns1"] = "";
  patch["om_ip_dns2"] = "";
  const auto result = config_store::update(patch.as<JsonObjectConst>(),
                                                   settings::SaveSource::Automatic);
  if (!result.ok())
  {
    LOGE(kTag, "forget: OM address not cleared: %s", settings::error_message(result.validation.error));
    return false;
  }
  return true;
}

} // namespace

// Key (RAM and NVS), an open TFTP session, pending delayed answers, files of volumes a: and m:,
// the OM address and the result of the last req_set_clu_ip; the engine drops the Storage boxes and closes its machine
// (all its memory freed, Z-39) and the scripts are loaded again, which finds none.  Every step runs
// even when an earlier one failed; the log names what failed.
void forget_project()
{
  Runtime &rt = runtime();
  LOGI(kTag, "forget project requested");
  if (rt.keys != nullptr)
  {
    rt.keys->forget();
  }
  // Without a project key TFTP is closed (it opens only after req_start_ftp with that key), and a
  // discovery or refresh_modules answer armed before the forget must not go out with the old state.
  // The running transaction ends before its files are removed (Z-862 audit A3-01, A3-11).
  stop_tftp();
  rt.pending.armed = false;
  rt.refresh_modules.cancel();
  // No project key is left to store, so an earlier failed write is no longer a problem.
  rt.key_store_failed = false;
  const bool key_ok = keys_nvs::clear();
  std::size_t files_failed = 0;
  if (rt.files_ok && rt.files != nullptr)
  {
    files_failed = rt.files->remove_project_files();
  }
  const bool ip_ok = clear_om_address();
  rt.om_ip_result_set = false;
  rt.om_req_ip[0] = '\0';
  // Z-39 (operator 2026-10-12): the engine drops the Storage boxes and closes the machine of the forgotten project,
  // its memory freed at once; the reload below opens a new one (without om.lua it runs the emergency script, F-74).
  engine::forget();
  engine::reload();
  publish_status();
  if (key_ok && files_failed == 0 && ip_ok)
  {
    LOGI(kTag, "project forgotten");
  }
  else
  {
    LOGW(kTag, "project forgotten with errors: key %s, files left %u, OM address %s", key_ok ? "ok" : "failed",
         static_cast<unsigned>(files_failed), ip_ok ? "ok" : "failed");
  }
}

} // namespace grenton::internal
