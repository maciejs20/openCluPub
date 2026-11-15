// a:\WATCHDOG.LOG on the panel (D-40, F-94, P-16): after every restart caused by the task watchdog, the line the CLU
// watchdog_monitor_task writes at the expiry is appended once, through the file store, within the store and
// file limits.  The data (the task or request user the watchdog named, its handle, times) come from the supervisor's
// RTC breadcrumbs; the decisions, the CLU task name (grenton = Lua_Task, A-11) and the text from
// lib/core/clu_watchdog_log.  Grenton task only (Grenton files belong to that task).

#include "grenton/internal/runtime.h"

#include <ctime>

#include "app/app_config.h"
#include "clu_watchdog_log.h"
#include "core/log.h"
#include "core/supervisor.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";

// The line was written, refused or not needed: nothing more in this run.  Grenton task only.
bool s_done = false;

// Broken-down time of the line: local time of the expiry, or the time since start from 1970-01-01 (UTC)
// when the clock was never set before the expiry.  False when the conversion fails.
bool line_time(clu_watchdog_log::Step step, std::int64_t expiry, std::uint32_t isr_ms, std::tm &out)
{
  if (step == clu_watchdog_log::Step::WriteKnown)
  {
    const time_t t = static_cast<time_t>(expiry);
    return localtime_r(&t, &out) != nullptr;
  }
  const time_t t = static_cast<time_t>(isr_ms / 1000u);
  return gmtime_r(&t, &out) != nullptr;
}

// Formats and appends the line when it fits the store; logs the result once.
void write_line(clu_watchdog_log::Step step, const supervisor::WatchdogExpiry &exp, std::int64_t expiry)
{
  Runtime &rt = runtime();
  std::tm tm{};
  char line[clu_watchdog_log::kLineCap];
  const char *name = clu_watchdog_log::clu_task_name(exp.task, cfg::kTaskGrenton.name);
  const std::size_t n = line_time(step, expiry, exp.isr_ms, tm)
                            ? clu_watchdog_log::format_line(tm, exp.task_ptr, name, line, sizeof line)
                            : 0;
  if (n == 0)
  {
    LOGW(kTag, "WATCHDOG.LOG: line not built");
    return;
  }
  // The CLU never trims the file; the panel keeps the limits of its store (TFTP upload limits).
  const std::size_t file_bytes = rt.files->stored_file_bytes(tftp::Volume::A, clu_watchdog_log::kFileName);
  if (!clu_watchdog_log::fits(rt.files->store_bytes(), file_bytes, n, cfg::kGrentonStoreMaxBytes,
                              cfg::kGrentonFileMaxBytes))
  {
    LOGW(kTag, "WATCHDOG.LOG: store full, line dropped");
    return;
  }
  if (!rt.files->append_file(tftp::Volume::A, clu_watchdog_log::kFileName, line, n))
  {
    LOGW(kTag, "WATCHDOG.LOG: append failed");
    return;
  }
  LOGI(kTag, "WATCHDOG.LOG: expiry of task %s written", name);
}

} // namespace

// Once per run: decides from the supervisor data and the clock whether the line is written now, later or
// never.  Waits only for the file store and, when the expiry time is known, for the clock of this run.
void step_watchdog_log(bool clock_set)
{
  Runtime &rt = runtime();
  if (s_done || !rt.files_ok || rt.files == nullptr)
  {
    return;
  }
  const supervisor::WatchdogExpiry exp = supervisor::previous_watchdog_expiry();
  const std::int64_t expiry = clu_watchdog_log::expiry_epoch(exp.wall_s, exp.wall_at_ms, exp.isr_ms);
  const clu_watchdog_log::Step step = clu_watchdog_log::decide(exp.expired, expiry >= 0, clock_set);
  if (step == clu_watchdog_log::Step::Wait)
  {
    return;
  }
  s_done = true;
  if (step != clu_watchdog_log::Step::Nothing)
  {
    write_line(step, exp, expiry);
  }
}

} // namespace grenton::internal
