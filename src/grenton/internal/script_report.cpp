// Project engine report of the grenton module for the dashboard (grenton.h ScriptReport): the Lua engine publishes its
// state here and the web server copies it.  Built on every board with the CLU emulation.
// Threads: publish_script_report() from the grenton task; copy_script_report() from any task.  Invariant: the report
// is read and written only under s_mu (bounded waits).

#include "grenton/grenton.h"
#include "grenton/internal/runtime.h"

#include <atomic>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "app/app_config.h"
#include "core/rtos_lock.h"

namespace grenton
{
namespace
{

// Mutex of the report (static buffer, created by the first publish and published with a release store; a reader
// before it gets the empty report).  The pointer is an atomic in internal RAM (load/store only).
std::atomic<SemaphoreHandle_t> s_mu{nullptr};
StaticSemaphore_t s_mu_buf;
// The report, under s_mu.
ScriptReport s_report;

} // namespace

namespace internal
{

// Copies the report under the lock.  A lock wait that runs out keeps the old report until the next publish.
void publish_script_report(const ScriptReport &report)
{
  if (s_mu.load(std::memory_order_acquire) == nullptr)
  {
    s_mu.store(xSemaphoreCreateMutexStatic(&s_mu_buf), std::memory_order_release);
  }
  const rtos::MutexLock lock(s_mu.load(std::memory_order_acquire), pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (!lock.locked())
  {
    return;
  }
  s_report = report;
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

} // namespace grenton
