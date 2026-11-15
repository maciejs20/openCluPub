// Project engine report of the grenton module for the dashboard (grenton.h ScriptReport, ScriptAnomaly): the engine
// publishes its state here (src/grenton/lite/ also the anomaly list of the last load, src/grenton/script/ none); the
// web server copies them.  Engine-neutral and built on every board (the same JSON on every board, G6).
// Threads: publish_script_report() from the grenton task; copy_script_report() / copy_script_anomalies() from any
// task.  Invariant: the report and the list are read and written only under s_mu (bounded waits); the list block is
// taken once with the first anomaly to list (board::kLimits.static_anomalies entries, none on a Lua board) and kept
// for the run.

#include "grenton/grenton.h"
#include "grenton/internal/runtime.h"

#include <atomic>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"

namespace grenton
{
namespace
{

constexpr const char *kTag = "clu";

// Mutex of the report (static buffer, created by the first publish and published with a release store; a reader
// before it gets the empty report).  The pointer is an atomic in internal RAM (load/store only).
std::atomic<SemaphoreHandle_t> s_mu{nullptr};
StaticSemaphore_t s_mu_buf;
// The report and the anomaly list (a block of board::kLimits.static_anomalies entries), under s_mu.
ScriptReport s_report;
ScriptAnomaly *s_list = nullptr;
std::size_t s_count = 0;

} // namespace

namespace internal
{

// Copies the report and up to static_anomalies entries read through `entry` under the lock; the list block is taken at
// the first publish with an anomaly (logged once when it cannot be).  A lock wait that runs out keeps the old report
// until the next publish.
void publish_script_report(const ScriptReport &report, std::size_t count,
                           void (*entry)(const void *ctx, std::size_t i, ScriptAnomaly &out), const void *ctx)
{
  if (s_mu.load(std::memory_order_acquire) == nullptr)
  {
    s_mu.store(xSemaphoreCreateMutexStatic(&s_mu_buf), std::memory_order_release);
  }
  constexpr std::size_t kCap = board::kLimits.static_anomalies;
  static bool s_list_tried = false;
  // Taken with the first anomaly to list (a board without a project needs none, operator 2026-10-19 RAM layout).
  if (!s_list_tried && kCap > 0 && count > 0)
  {
    s_list_tried = true;
    s_list = static_cast<ScriptAnomaly *>(psram::allocate(kCap * sizeof(ScriptAnomaly), "script anomalies", kTag));
    if (s_list == nullptr)
    {
      LOGW(kTag, "script anomaly list not allocated (%u B)", static_cast<unsigned>(kCap * sizeof(ScriptAnomaly)));
    }
  }
  const rtos::MutexLock lock(s_mu.load(std::memory_order_acquire), pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  s_report = report;
  s_count = 0;
  for (std::size_t i = 0; s_list != nullptr && entry != nullptr && i < count && i < kCap; ++i)
  {
    entry(ctx, i, s_list[s_count++]);
  }
}

} // namespace internal

// Copy under the lock; the empty report before the first publish.
bool copy_script_report(ScriptReport &out)
{
  const SemaphoreHandle_t mu = s_mu.load(std::memory_order_acquire);
  if (mu == nullptr)
  {
    out = ScriptReport{};
    return true;
  }
  const rtos::MutexLock lock(mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  out = s_report;
  return true;
}

// Copy of the list under the lock.
std::size_t copy_script_anomalies(ScriptAnomaly *out, std::size_t cap)
{
  const SemaphoreHandle_t mu = s_mu.load(std::memory_order_acquire);
  if (mu == nullptr || out == nullptr)
  {
    return 0;
  }
  const rtos::MutexLock lock(mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    return 0;
  }
  std::size_t n = 0;
  for (; n < s_count && n < cap; ++n)
  {
    out[n] = s_list[n];
  }
  return n;
}

} // namespace grenton
