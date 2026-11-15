// CLU emergency mode side effects on the panel (Z-106, F-74): the default a:\EMERGNCY.LUA written when
// it is missing, the Lua error history a:\ERROR_LUA.TXT (appended per load error, removed after a
// normal start, read once when emergency mode starts) and the telnet line of logging_emergency_task
// every 2 s.  Decisions are in lib/clu/clu_emergency; this file does the file and log calls.
// Grenton task only (Grenton files and the Lua VM belong to that task).

#include "grenton/internal/runtime.h"

#include <cstring>

#include "clu_emergency.h"
#include "core/log.h"
#include "core/psram.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";
// History read back (kHistoryReadMax bytes, LOG_LUA_ERROR_READ_LEN_MAX) plus the NUL.
constexpr std::size_t kHistoryCap = clu_emergency::kHistoryReadMax + 1;
// Telnet text: the fixed words, the longest reason (about 70 characters) and the history.
constexpr std::size_t kLineCap = kHistoryCap + 192;

// History buffer, allocated once in PSRAM on first use; nullptr without memory.
char *history_buf()
{
  static char *buf = nullptr;
  if (buf == nullptr)
  {
    buf = static_cast<char *>(psram::allocate(kHistoryCap, "lua_error_history", kTag));
  }
  return buf;
}

// Telnet line buffer, allocated once in PSRAM on first use; nullptr without memory.
char *line_buf()
{
  static char *buf = nullptr;
  if (buf == nullptr)
  {
    buf = static_cast<char *>(psram::allocate(kLineCap, "emergency_line", kTag));
  }
  return buf;
}

} // namespace

// True when `name` of volume a: can be opened for reading (a stored or a generated file), as the
// fopen(..., "r") checks of _get_emergency_reason and Lua_Task.
bool file_opens(FileStore &files, const char *name)
{
  return files.file_readable(tftp::Volume::A, name);
}

// Writes the CLU default emergency script when a:\EMERGNCY.LUA is missing (LuaRunEmergency,
// dump:445532).  Returns true when the file exists afterwards.
bool ensure_emergency_script()
{
  Runtime &rt = runtime();
  if (!rt.files_ok || rt.files == nullptr)
  {
    return false;
  }
  if (file_opens(*rt.files, clu_emergency::kScriptName))
  {
    return true;
  }
  const bool ok = rt.files->write_file(tftp::Volume::A, clu_emergency::kScriptName, clu_emergency::kDefaultScript,
                                       sizeof clu_emergency::kDefaultScript - 1);
  if (ok)
  {
    LOGI(kTag, "emergency: default EMERGNCY.LUA written");
  }
  else
  {
    LOGW(kTag, "emergency: EMERGNCY.LUA not written");
  }
  return ok;
}

// Appends `error` and "\n" to a:\ERROR_LUA.TXT unless the first 2048 bytes already contain it
// (logging_save_lua_error_file, dump:433791).  Nothing for an empty text.
void save_lua_error(const char *error)
{
  Runtime &rt = runtime();
  char *history = history_buf();
  if (!rt.files_ok || rt.files == nullptr || history == nullptr || error == nullptr || error[0] == '\0')
  {
    return;
  }
  rt.files->read_file_head(tftp::Volume::A, clu_emergency::kErrorFileName, history, kHistoryCap);
  if (!clu_emergency::error_needs_append(history, error))
  {
    return;
  }
  if (!rt.files->append_file(tftp::Volume::A, clu_emergency::kErrorFileName, error, std::strlen(error)) ||
      !rt.files->append_file(tftp::Volume::A, clu_emergency::kErrorFileName, "\n", 1))
  {
    LOGW(kTag, "emergency: ERROR_LUA.TXT append failed");
  }
}

// Removes a:\ERROR_LUA.TXT like logging_delete_lua_error_file (dump:433894-433995, F-99): a missing file is
// not an error; a failed removal is logged.
void remove_lua_error_history()
{
  Runtime &rt = runtime();
  if (rt.files_ok && rt.files != nullptr && !rt.files->remove_file(tftp::Volume::A, clu_emergency::kErrorFileName))
  {
    LOGW(kTag, "emergency: ERROR_LUA.TXT not removed");
  }
}

// Called after every script load: in emergency mode reads the history once and arms the 2 s telnet
// line (logging_emergency_task); after a normal start removes a:\ERROR_LUA.TXT and stops the line, as
// Init_Task does 1 s after its Lua start when the CLU is not in emergency mode (dump 0xdd67e-0xdd698, F-99).
// The panel loads the scripts again where the CLU restarts, so every load counts as a start.
void note_emergency_state(std::uint32_t now)
{
  Runtime &rt = runtime();
  if (rt.emergency_mode)
  {
    char *history = history_buf();
    if (history != nullptr && rt.files_ok && rt.files != nullptr)
    {
      rt.files->read_file_head(tftp::Volume::A, clu_emergency::kErrorFileName, history, kHistoryCap);
    }
    if (rt.work != nullptr)
    {
      rt.work->emergency_log.start(now);
    }
    return;
  }
  if (rt.work != nullptr)
  {
    rt.work->emergency_log.stop();
  }
  if (rt.scripts_loaded)
  {
    remove_lua_error_history();
  }
}

// Every kLogPeriodMs in emergency mode: queues the CLU-type telnet line with the reason chosen by file
// presence now and the history read when emergency mode started.
void step_emergency_log(std::uint32_t now)
{
  Runtime &rt = runtime();
  if (rt.work == nullptr || !rt.work->emergency_log.due(now))
  {
    return;
  }
  char *line = line_buf();
  const char *history = history_buf();
  if (line == nullptr || history == nullptr || !rt.files_ok || rt.files == nullptr)
  {
    return;
  }
  const char *reason = clu_emergency::reason(file_opens(*rt.files, clu_emergency::kMainName),
                                             file_opens(*rt.files, clu_emergency::kConfigName));
  if (clu_emergency::format_line(reason, history, line, kLineCap) > 0)
  {
    rt.telnet.log(telnetlog::Type::Clu, telnetlog::kLevelClu, true, "%s", line);
  }
}

} // namespace grenton::internal
