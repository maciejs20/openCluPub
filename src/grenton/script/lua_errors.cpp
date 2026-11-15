// Runtime Lua errors of the running project in the panel log and /api/status (Z-880, src/grenton/script/, built only
// with Lua): every loop pass takes the errors the Vm queued (event handlers and resumed coroutines), logs them through
// the per-source limit of clu_engine_core (error_log_limit) and keeps the count and the last error for
// grenton::copy_lua_errors().  The CLU itself writes nothing for these errors: coroutine_man_process frees a failed
// coroutine without a line (dump:250454-250532, 0x8cbe8-0x8cc0a), so the panel log line is panel management, not a
// CLU-visible output.  Grenton task only, except copy_lua_errors() (any task, under status_mu).

#include "grenton/script/script.h"

#include <Arduino.h>

#include <cstdio>
#include <cstring>

#include "app/app_config.h"
#include "core/log.h"
#include "core/rtos_lock.h"
#include "error_log_limit.h"
#include "grenton/grenton.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";
// Source key of the errors the Vm counted but could not queue (more distinct errors in one pass than its queue).
constexpr std::int32_t kUnqueuedSource = -2;
// Room of one log line: the entry's characters minus the "<tag>: " prefix of applog::write, plus the NUL.
constexpr std::size_t kLineCap = cfg::kLogTextMax - (sizeof "clu: " - 1) + 1;

static_assert(sizeof(LuaErrorReport{}.text) == runtime::kLuaErrorTextCap, "report text holds a queued Lua text");

// The limit's table and state (grenton task only); 24 B per source.
runtime::ErrorLogSource s_sources[cfg::kGrentonLuaErrorLogSources];
constexpr runtime::ErrorLogTiming kTiming{cfg::kGrentonLuaErrorLogGapMs, cfg::kGrentonLuaErrorLogRepeatMs};
runtime::ErrorLogLimit s_limit(s_sources, cfg::kGrentonLuaErrorLogSources, kTiming);
// Vm::lua_errors() at the last pass: a lower count means the Vm was closed (a new project); grenton task only.
std::uint32_t s_seen = 0;
// The report for /api/status: written by the grenton task, read by any task, both under status_mu.
LuaErrorReport s_report;

// Lua symbol of the object in sender slot `sender` (e.g. "DIN1269", "CLU100000002"); "(queue full)" for the errors
// the Vm could not queue; "-" for a coroutine without an object or a slot not known.
const char *source_name(const runtime::Vm &vm, std::int32_t sender)
{
  if (sender == kUnqueuedSource)
  {
    return "(queue full)";
  }
  int class_id = 0;
  std::uint32_t address = 0;
  const char *symbol = nullptr;
  if (sender >= 0 && vm.object_at(static_cast<int>(sender), class_id, address, symbol) && symbol != nullptr &&
      symbol[0] != '\0')
  {
    return symbol;
  }
  return "-";
}

// Logs the count line of `repeats` unlogged errors of `source`.
void log_count(const runtime::Vm &vm, std::int32_t source, std::uint32_t repeats)
{
  char line[kLineCap];
  runtime::format_error_count_line(line, sizeof line, source_name(vm, source), repeats);
  LOGW(kTag, "%s", line);
}

// Passes one error (or a group of `count`) of `source` through the limit and logs what it says; `text` nullptr for
// the unqueued group, which has no text and is logged as a count (this group and its earlier unlogged ones).
void limit_and_log(const runtime::Vm &vm, std::int32_t source, const char *site, const char *text, std::uint32_t count,
                   std::uint32_t now)
{
  const runtime::ErrorLogLine d = s_limit.on_error(source, runtime::error_text_hash(text), count, now);
  if (d.evicted)
  {
    log_count(vm, d.evicted_source, d.evicted_repeats);
  }
  if (!d.log)
  {
    return;
  }
  if (text == nullptr)
  {
    log_count(vm, source, d.repeats + 1);
    return;
  }
  char line[kLineCap];
  runtime::format_error_line(line, sizeof line, source_name(vm, source), site, d.repeats, text);
  LOGW(kTag, "%s", line);
}

// Copies the newest taken error and the Vm's count into the report (under status_mu; a busy lock skips this pass,
// the next pass writes the count again).
void publish_report(const runtime::Vm &vm, const runtime::LuaError *last, std::uint32_t now)
{
  Runtime &rt = runtime();
  rtos::MutexLock lock(rt.status_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  s_report.count = vm.lua_errors();
  if (last != nullptr)
  {
    s_report.last_ms = now;
    std::snprintf(s_report.object, sizeof s_report.object, "%s", source_name(vm, last->sender));
    std::snprintf(s_report.text, sizeof s_report.text, "%s", last->text);
  }
}

} // namespace

// A new project: the limit forgets its sources (their slots name other objects now).  Grenton task, after a
// successful load and when the Vm count went down.
void reset_lua_error_log()
{
  s_limit.reset();
}

// Takes every queued error, logs it through the limit, logs the errors the Vm could not queue and the counts that
// are due, then refreshes the report when something changed.
void step_log_lua_errors()
{
  const ScriptState &s = script();
  if (s.lua == nullptr)
  {
    return;
  }
  runtime::Vm &vm = *s.lua;
  const auto now = static_cast<std::uint32_t>(millis());
  if (vm.lua_errors() < s_seen)
  {
    reset_lua_error_log();
  }
  s_seen = vm.lua_errors();
  runtime::LuaError e;
  runtime::LuaError last;
  bool took = false;
  while (vm.take_lua_error(e))
  {
    limit_and_log(vm, e.sender, e.site == runtime::LuaErrorSite::Resume ? "resume" : "start", e.text, e.count, now);
    last = e;
    took = true;
  }
  const std::uint32_t unqueued = vm.take_lua_errors_unqueued();
  if (unqueued != 0)
  {
    limit_and_log(vm, kUnqueuedSource, nullptr, nullptr, unqueued, now);
  }
  std::int32_t source = 0;
  std::uint32_t repeats = 0;
  while (s_limit.take_due(now, source, repeats))
  {
    log_count(vm, source, repeats);
  }
  if (took || s_report.count != vm.lua_errors())
  {
    publish_report(vm, took ? &last : nullptr, now);
  }
}

} // namespace grenton::internal

namespace grenton
{

// Copy of the report under status_mu.  Any task.
bool copy_lua_errors(LuaErrorReport &out)
{
  internal::Runtime &rt = internal::runtime();
  if (rt.status_mu == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(rt.status_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  out = internal::s_report;
  return true;
}

} // namespace grenton
