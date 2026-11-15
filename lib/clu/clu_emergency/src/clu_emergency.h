#pragma once

// CLU emergency mode decisions (Z-106, F-74), pure logic for the grenton task:
// - the default a:\EMERGNCY.LUA that LuaRunEmergency writes when the file is missing (dump:445532),
// - the Lua error history a:\ERROR_LUA.TXT: an error is appended only when the stored text does not
//   contain it yet (logging_save_lua_error_file, dump:433791), read back up to 2048 bytes,
// - the periodic telnet line of logging_emergency_task (every 2000 ms, dump:433758) with the reason
//   chosen by file presence as _get_emergency_reason (dump:433722).
// - the bad main.lua of Lua_Task (dump:445584-445754, F-93): a script that ends in under 5 s while
//   a:\main.lua exists is renamed to a:\bad_m.lua and the CLU resets; the next start finds no main.lua
//   (its load fails) and runs the emergency script, so it stays there until a new main.lua arrives (D-39);
//   the same rename at SYSTEM.Init when a:\config.txt is missing (lSystem_ReadConfigTxt).
// - the removal of a:\ERROR_LUA.TXT by Init_Task (dump:431923-432339, F-99): once per start, 1000 ms after
//   the Lua task is created, when the CLU is not in emergency mode at that moment
//   (logging_delete_lua_error_file, dump:433894-433995).
// Telnet logging forced on in emergency mode is a state of the telnet queue (telnetlog::Queue::force_logging).
// No hardware, no logging, no shared state; the caller owns every object.

#include <cstddef>
#include <cstdint>

namespace clu_emergency
{

// default_emergncy of LuaRunEmergency (dump:445543), byte for byte.
inline constexpr char kDefaultScript[] =
    "SYSTEM.Init()\r\nfunction checkAlive()\r\n     return \"emergency\"\r\nend\r\n\r\n"
    "repeat\r\n        SYSTEM.Loop()\r\nuntil 1==2\r\n";
// File names on volume a: (CLU "a:\\emergncy.lua", LOG_LUA_ERROR_PATH, "a:\\main.lua", "a:\\config.txt").
inline constexpr const char *kScriptName = "EMERGNCY.LUA";
inline constexpr const char *kErrorFileName = "ERROR_LUA.TXT";
inline constexpr const char *kMainName = "MAIN.LUA";
inline constexpr const char *kConfigName = "CONFIG.TXT";
// "a:\\bad_m.lua" of Lua_Task, the name main.lua gets after a quick end.
inline constexpr const char *kBadMainName = "BAD_M.LUA";
// Lua_Task: `time_rtc_end.seconds - time_rtc_start.seconds < 5` marks main.lua as bad.
inline constexpr std::uint32_t kQuickEndMs = 5000;
// LOG_LUA_ERROR_READ_LEN_MAX: bytes of the error file read for the history and the duplicate check.
inline constexpr std::size_t kHistoryReadMax = 2048;
// LOG_EMERGENCY_PERIOD: _time_delay(2000) before every line of logging_emergency_task.
inline constexpr std::uint32_t kLogPeriodMs = 2000;
// Init_Task: `_time_delay(1000)` after `_task_create(0, LUA_TASK, 0)`, then the emergency check (0xdd676).
inline constexpr std::uint32_t kStartCheckMs = 1000;

// _get_emergency_reason: "" when a:\main.lua opens; otherwise the discovery or configuration hint
// depending on a:\config.txt.
const char *reason(bool main_lua_exists, bool config_txt_exists);

// lSystem_ReadConfigTxt at the first SYSTEM.Init (5.15.24 N:141668-141716): without a:\config.txt and with
// a:\main.lua present, main.lua is renamed to bad_m.lua (an old one removed) and the CLU resets; true then.
bool init_needs_bad_main(bool config_txt_exists, bool main_lua_exists);

// What follows a failed script load (D-39; ReadError: Z-881, docs/odstepstwa.md A-128).
enum class FailAction : std::uint8_t
{
  Emergency,        // emergency mode now, no restart
  RenameAndRestart, // a:\MAIN.LUA → a:\BAD_M.LUA (an old one removed first), then a board restart
  ReadError,        // panel addition: emergency mode with cause read_error, no rename, no a:\ERROR_LUA.TXT entry,
                    // one delayed load retry (a stored project file existed but could not be read)
};

// Lua_Task: RenameAndRestart when a:\main.lua exists and the load ended in under kQuickEndMs ms;
// Emergency otherwise (no main.lua to rename, or a script that ran 5 s or longer).
FailAction on_load_failure(bool main_lua_exists, std::uint32_t elapsed_ms);

// The panel's choice after a failed load (Z-881): ReadError when a stored file of the project existed but could not be
// read during the load (`read_error`), whatever else holds - the CLU decisions act only on a missing file; otherwise
// on_load_failure().
FailAction after_load_failure(bool read_error, bool main_lua_exists, std::uint32_t elapsed_ms);

// Init_Task checks emergency mode kStartCheckMs after the Lua start and removes a:\ERROR_LUA.TXT when the
// CLU is not in it.  A load that fails `elapsed_ms` after its start was not yet in emergency mode at that
// check when `elapsed_ms` >= kStartCheckMs: the old history is removed before the new error is saved.  An
// earlier failure was already in emergency mode at the check: the history is kept.  A load that succeeds
// removes the history in either case (the caller does that after the load).
bool clear_history_before_error(std::uint32_t elapsed_ms);

// True when `error` is not empty and not already contained in `history` (strstr == NULL in
// logging_save_lua_error_file); the caller then appends `error` and "\n".
bool error_needs_append(const char *history, const char *error);

// Writes the telnet text of logging_emergency_task:
// "[CLU] Emergency mode caused by:\n<reason>\nHistorical LUA logs:\n<history>\n".  Returns the length,
// or 0 when it does not fit in `cap` (nothing useful in `out` then).
std::size_t format_line(const char *reason_text, const char *history, char *out, std::size_t cap);

// Period of the emergency line.  start() at entering emergency mode, stop() when it ends; due() is
// true every kLogPeriodMs, the first time kLogPeriodMs after start() (the CLU task waits before its
// first line).  Wrap-safe millisecond clock passed by the caller.
class Ticker
{
public:
  void start(std::uint32_t now);
  void stop();
  bool active() const;
  // True when a line is due at `now`; the next one is then kLogPeriodMs later.
  bool due(std::uint32_t now);

private:
  bool active_ = false;
  std::uint32_t next_ = 0;
};

// Content check of a:\EMERGNCY.LUA for an engine that cannot run Lua (the static engine, A-100): the file is fed in
// chunks split anywhere; matches() tells after the last chunk whether it was kDefaultScript byte for byte (its
// checkAlive answers "emergency").
class DefaultScriptCheck
{
public:
  // Takes the next `n` bytes of the file.
  void feed(const char *data, std::size_t n);
  // The bytes fed so far are exactly kDefaultScript.
  bool matches() const;

private:
  std::size_t pos_ = 0;
  bool differs_ = false;
};

} // namespace clu_emergency
