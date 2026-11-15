// CLU object host functions of the grenton module shared by both engines: CLU features 22 NTPServer and 23 TimeZone
// stored as panel settings (D-23, config_store the one source of truth), and the CLU log a:\LOG.TXT (P-17, like
// lLocalCluClass_AddToLog / _Log, 5.13.02 dump:274840-274980): the a:\LOGS.ON check of init_logging and the append
// of one entry with CRLF (the store limits act as a full CLU disk: the write fails silently).  Engine-neutral, built
// on every board.  Grenton task only (FileStore is not thread-safe).

#include "grenton/internal/runtime.h"

#include <ArduinoJson.h>

#include "app/app_config.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/psram.h"

namespace grenton::internal
{

namespace
{
constexpr const char *kTag = "clu";
// a:\logs.on of init_logging (the file is only uploaded, nothing on the CLU creates it).
constexpr const char *kLogsOnName = "LOGS.ON";
} // namespace

// Stores the NTP server and the time zone given (nullptr / a negative zone: unchanged) through config_store; true when
// accepted.  OnInit sets these features at every script load; config_store writes no NVS when the value did not
// change.
bool store_time_config(const char *ntp_server, std::int64_t time_zone)
{
  JsonDocument patch(psram::json());
  if (ntp_server != nullptr)
  {
    patch["ntp_server"] = ntp_server;
  }
  if (time_zone >= 0)
  {
    patch["time_zone"] = static_cast<std::uint32_t>(time_zone);
  }
  const config_store::UpdateResult r = config_store::update(patch.as<JsonObjectConst>(),
                                                   settings::SaveSource::Automatic);
  if (!r.ok())
  {
    LOGW(kTag, "clu time setting rejected (status %u, %s: %s)", static_cast<unsigned>(r.status),
         r.validation.field != nullptr ? r.validation.field : "-", settings::error_message(r.validation.error));
    return false;
  }
  if ((r.changed & config_store::kChangedTime) != 0)
  {
    if (ntp_server != nullptr)
    {
      LOGI(kTag, "NTP server set from OM: %s", ntp_server);
    }
    if (time_zone >= 0)
    {
      LOGI(kTag, "time zone set from OM: %ld", static_cast<long>(time_zone));
    }
  }
  return true;
}

// True when a:\LOGS.ON opens now.
bool clu_log_enabled()
{
  Runtime &rt = runtime();
  return rt.files != nullptr && rt.files_ok && file_opens(*rt.files, kLogsOnName);
}

// Appends the entry with "\r\n" to a:\LOG.TXT when the store limits allow it (a write past them fails like a full CLU
// disk, without an error to the script); false then or without the file store.
bool clu_log_append(const char *text, std::size_t n)
{
  Runtime &rt = runtime();
  if (rt.files == nullptr || !rt.files_ok)
  {
    return false;
  }
  const std::size_t entry = n + 2;
  if (rt.files->store_bytes() + entry > cfg::kGrentonStoreMaxBytes ||
      rt.files->clu_log_bytes() + entry > cfg::kGrentonFileMaxBytes)
  {
    return false;
  }
  return rt.files->append_clu_log(text, n);
}

} // namespace grenton::internal
