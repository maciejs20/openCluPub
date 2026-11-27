// CLU emergency mode decisions (clu_emergency.h, Z-106): reason, error history, telnet line, period.

#include "clu_emergency.h"

#include <cstdio>
#include <cstring>

#include "ms_clock.h"

namespace clu_emergency
{

// File-presence choice of _get_emergency_reason (dump:433722-433757).
const char *reason(bool main_lua_exists, bool config_txt_exists)
{
  if (main_lua_exists)
  {
    return "";
  }
  if (!config_txt_exists)
  {
    return "no file \"a:\\config.txt\", \"a:\\main.lua\". Suggestion: discovery";
  }
  return "no file \"a:\\main.lua\". Suggestion: send configuration";
}

// lSystem_ReadConfigTxt: rename and reset only without config.txt and with main.lua.
bool init_needs_bad_main(bool config_txt_exists, bool main_lua_exists)
{
  return !config_txt_exists && main_lua_exists;
}

// Lua_Task after Lua_Execute (dump:445600-445660): rename and reset only for a quick end with main.lua.
FailAction on_load_failure(bool main_lua_exists, std::uint32_t elapsed_ms)
{
  return (main_lua_exists && elapsed_ms < kQuickEndMs) ? FailAction::RenameAndRestart : FailAction::Emergency;
}

// A read error wins over the CLU rule: the file the CLU rule would rename was not shown to be bad.
FailAction after_load_failure(bool read_error, bool main_lua_exists, std::uint32_t elapsed_ms)
{
  return read_error ? FailAction::ReadError : on_load_failure(main_lua_exists, elapsed_ms);
}

// The check of Init_Task runs at kStartCheckMs; a failure at or after it found the CLU not yet in emergency.
bool clear_history_before_error(std::uint32_t elapsed_ms)
{
  return elapsed_ms >= kStartCheckMs;
}

// Duplicate check of logging_save_lua_error_file (strstr on the history read back).
bool error_needs_append(const char *history, const char *error)
{
  if (error == nullptr || error[0] == '\0')
  {
    return false;
  }
  return history == nullptr || std::strstr(history, error) == nullptr;
}

// Text of the LOG_CLU line of logging_emergency_task.
std::size_t format_line(const char *reason_text, const char *history, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return 0;
  }
  const int wrote = std::snprintf(out, cap, "[CLU] Emergency mode caused by:\n%s\nHistorical LUA logs:\n%s\n",
                                  reason_text != nullptr ? reason_text : "", history != nullptr ? history : "");
  if (wrote < 0 || static_cast<std::size_t>(wrote) >= cap)
  {
    out[0] = '\0';
    return 0;
  }
  return static_cast<std::size_t>(wrote);
}

// Arms the period; the first line is due kLogPeriodMs after `now`.
void Ticker::start(std::uint32_t now)
{
  active_ = true;
  next_ = now + kLogPeriodMs;
}

// Disarms the period.
void Ticker::stop()
{
  active_ = false;
}

// True between start() and stop().
bool Ticker::active() const
{
  return active_;
}

// Fires when the armed deadline passed; the next deadline counts from `now` like _time_delay.
bool Ticker::due(std::uint32_t now)
{
  if (!active_ || !ms_clock::reached(now, next_))
  {
    return false;
  }
  next_ = now + kLogPeriodMs;
  return true;
}

// Compares byte by byte with the default text; a byte past its end or a different byte is a mismatch for good.
void DefaultScriptCheck::feed(const char *data, std::size_t n)
{
  constexpr std::size_t kLen = sizeof kDefaultScript - 1;
  for (std::size_t i = 0; i < n && !differs_; ++i)
  {
    differs_ = pos_ >= kLen || data[i] != kDefaultScript[pos_];
    ++pos_;
  }
}

// The whole default text and nothing more.
bool DefaultScriptCheck::matches() const
{
  return !differs_ && pos_ == sizeof kDefaultScript - 1;
}

} // namespace clu_emergency
