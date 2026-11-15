// Files the CLU writes itself, written by the panel when the CLU would write them (F-102), after which they are
// ordinary files of the store (TFTP, the shell `del`, `ren`, `copy` work on them):
//  - CONFIG.JSON: create_config_json 1 s after a generation request (handle_config_generate) - the first
//    l_system_loop after the start and req_refresh_config (l_system_loop dump:377399, dump:360332);
//  - CONFIG.JSON and CONFIG.TXT: create_config_file before a discovery or refresh_modules answer (dump:377417,
//    dump:377433);
//  - m:DIAGNOSTIC_PACK.JSON: diagnosticPackRefresh before its answer (dump:387256);
//  - DEBUG.BIN and CLOUD-PUBLIC.CRT: written at the first request after the start when missing (the panel has no
//    DumpDebug method and no certificate generation; docs/odstepstwa.md section 3).
// Grenton task only; the module state below is written and read by the grenton task only.

#include "grenton/internal/runtime.h"

#include "core/log.h"
#include "grenton/clu/files/file_store.h"
#include "task_loop.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";

// True once the files of the first request after the start were checked (DEBUG.BIN, CLOUD-PUBLIC.CRT).
bool s_boot_files_done = false;
// CONFIG.JSON generation request of the CLU (gen_request and gen_request_ts).
bool s_armed = false;
std::uint32_t s_since = 0;

// Writes one file through the store; a failure is logged (events are rare: requests of Object Manager).
bool write_one(tftp::Volume volume, const char *name)
{
  Runtime &rt = runtime();
  if (!rt.files_ok || rt.files == nullptr)
  {
    return false;
  }
  if (!rt.files->regenerate(volume, name))
  {
    LOGW(kTag, "%s was not written", name);
    return false;
  }
  return true;
}

// Writes `name` only when it is missing; a failure is logged.
void write_if_missing(tftp::Volume volume, const char *name)
{
  Runtime &rt = runtime();
  if (rt.files_ok && rt.files != nullptr && !rt.files->regenerate_if_missing(volume, name))
  {
    LOGW(kTag, "%s was not written", name);
  }
}

} // namespace

namespace
{

// create_config_json: CONFIG.JSON written only when its text changed (memcmp over the old size, N:142181-142193); a
// failure is logged.
void write_config_json()
{
  Runtime &rt = runtime();
  if (rt.files_ok && rt.files != nullptr && !rt.files->regenerate_if_changed(tftp::Volume::A, "CONFIG.JSON"))
  {
    LOGW(kTag, "%s was not written", "CONFIG.JSON");
  }
}

} // namespace

// create_config_file: CONFIG.JSON first (create_config_json, only on a change), then CONFIG.TXT (always written,
// N:142230-142245).
void write_config_files()
{
  write_config_json();
  write_one(tftp::Volume::A, "CONFIG.TXT");
}

// diagnosticPackRefresh: the diagnostic JSON into m:DIAGNOSTIC_PACK.JSON.
bool write_diagnostic_pack()
{
  return write_one(tftp::Volume::M, "DIAGNOSTIC_PACK.JSON");
}

// handle_config_generate: a new request restarts the delay (gen_request_ts).
void arm_config_json(std::uint32_t now)
{
  s_armed = true;
  s_since = now;
}

// create_config_json when the request is due (task_loop::config_json_due); the first time also the files the panel
// writes once after the start.
void step_config_json(std::uint32_t now)
{
  if (!task_loop::config_json_due(s_armed, s_since, now))
  {
    return;
  }
  s_armed = false;
  write_config_json();
  if (!s_boot_files_done)
  {
    s_boot_files_done = true;
    write_if_missing(tftp::Volume::M, "DEBUG.BIN");
    write_if_missing(tftp::Volume::A, "CLOUD-PUBLIC.CRT");
  }
}

} // namespace grenton::internal
