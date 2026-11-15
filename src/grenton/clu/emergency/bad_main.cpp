// Bad main.lua of the CLU on the panel (D-39, F-93): a start of a:\MAIN.LUA that fails quickly (Lua_Task) renames it
// to a:\BAD_M.LUA (an old one removed first) and restarts the board through the supervisor; the next start finds no
// MAIN.LUA, its load fails with the open error and the emergency script runs, until a new MAIN.LUA arrives.  The same
// rename and restart at the first SYSTEM.Init when a:\CONFIG.TXT is missing (lSystem_ReadConfigTxt, 5.15.24
// N:141668-141716).  Before the CLU rule the panel's read error path (Z-881, docs/odstepstwa.md A-128): a project file
// that exists but could not be read is never renamed; emergency mode with cause read_error and one delayed retry.
// Decisions are in lib/clu/clu_emergency and lib/core/core_fs_probe; this file does the file calls and the restart.
// Grenton task only (Grenton files belong to that task).

#include "grenton/internal/runtime.h"

#include <Arduino.h>

#include "app/app_config.h"
#include "clu_emergency.h"
#include "fs_probe.h"
#include "grenton/engine.h"
#include "core/log.h"
#include "core/supervisor.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";

// Project load after a file read error (Z-881), grenton task only: the one delayed retry, whether the running load is
// that retry, and FileStore::read_failures() when the load started (a change = the load hit a read error).
fs_probe::ReadRetry s_read_retry;
bool s_load_is_retry = false;
std::uint32_t s_read_failures_at_load = 0;

// a:\MAIN.LUA -> a:\BAD_M.LUA, then the restart; with a failed rename the panel stays in emergency mode instead (no
// restart loop: MAIN.LUA would fail the same way at the next start).  `why` names the cause in the log.
void rename_bad_main_and_restart(const char *why)
{
  Runtime &rt = runtime();
  if (!rt.files->rename_file(tftp::Volume::A, clu_emergency::kMainName, clu_emergency::kBadMainName))
  {
    LOGE(kTag, "bad main.lua (%s): rename to BAD_M.LUA failed, no restart", why);
    return;
  }
  LOGW(kTag, "bad main.lua (%s): renamed to BAD_M.LUA, restart", why);
  supervisor::restart_now(supervisor::RestartReason::LuaScript);
}

} // namespace

// Starts the retry episode (a load not run by step_read_retry() begins a new one) and notes the read failure count.
void begin_project_load()
{
  Runtime &rt = runtime();
  s_read_retry.on_load_start(s_load_is_retry);
  s_load_is_retry = false;
  s_read_failures_at_load = rt.files != nullptr ? rt.files->read_failures() : 0;
}

// Lua_Task after Lua_Execute (dump:445600-445660) with the read error first (clu_emergency::after_load_failure,
// Z-881): read error -> cause and retry only; else history, then rename and restart after a quick end with main.lua.
void after_load_failure(std::uint32_t elapsed_ms, const char *error)
{
  Runtime &rt = runtime();
  const bool files = rt.files_ok && rt.files != nullptr;
  const bool read_error = files && rt.files->read_failures() != s_read_failures_at_load;
  const bool main_lua = files && file_opens(*rt.files, clu_emergency::kMainName);
  const clu_emergency::FailAction action = clu_emergency::after_load_failure(read_error, main_lua, elapsed_ms);
  if (action == clu_emergency::FailAction::ReadError)
  {
    note_emergency_cause(EmergencyCause::ReadError);
    const std::uint32_t now = static_cast<std::uint32_t>(millis());
    if (s_read_retry.on_read_error(now, cfg::kGrentonReadRetryMs))
    {
      LOGW(kTag, "project not loaded: file read error, retry in %lu ms",
           static_cast<unsigned long>(cfg::kGrentonReadRetryMs));
    }
    else
    {
      LOGE(kTag, "project not loaded: file read error again, emergency mode until the next load");
    }
    return;
  }
  // Init_Task removes the history 1 s after the Lua start unless the CLU is in emergency mode by then: a failure that
  // late comes after that removal (F-99).
  if (clu_emergency::clear_history_before_error(elapsed_ms))
  {
    remove_lua_error_history();
  }
  // As Lua_Execute of the CLU: the error text goes to a:\ERROR_LUA.TXT (Z-106).
  save_lua_error(error);
  if (action == clu_emergency::FailAction::RenameAndRestart)
  {
    LOGW(kTag, "main.lua ended after %lu ms", static_cast<unsigned long>(elapsed_ms));
    rename_bad_main_and_restart("quick end");
  }
}

// Runs the armed retry once it is due: disarmed first, so a reload that cannot run (no engine) does not repeat it.
void step_read_retry(std::uint32_t now)
{
  if (!s_read_retry.due(now))
  {
    return;
  }
  s_read_retry.on_load_start(true);
  LOGI(kTag, "project load retry after a file read error");
  s_load_is_retry = true;
  engine::reload();
  s_load_is_retry = false;
}

// SYSTEM.Init check hook of the Vm (set_config_check): true when a:\CONFIG.TXT opens.  Grenton task.
bool config_txt_opens(void *)
{
  Runtime &rt = runtime();
  return rt.files_ok && rt.files != nullptr && file_opens(*rt.files, clu_emergency::kConfigName);
}

// SYSTEM.Init without a:\CONFIG.TXT ("WAR: Unable to read config.txt"): with MAIN.LUA the rename and restart.
// Grenton task.
void bad_main_at_init(void *)
{
  Runtime &rt = runtime();
  if (!rt.files_ok || rt.files == nullptr)
  {
    return;
  }
  LOGW(kTag, "config.txt missing at SYSTEM.Init");
  if (clu_emergency::init_needs_bad_main(false, file_opens(*rt.files, clu_emergency::kMainName)))
  {
    rename_bad_main_and_restart("no config.txt");
  }
}

} // namespace grenton::internal
