// Published view of the PCF857x plugin and the plugins.h functions that read it (expanders, faults, binding issues,
// board device states, own I2C buses and their scans).  See pcf857x_view.h.
//
// Thread safety: s_view (PSRAM, allocated once by the cluplug task) is written and read only under s_mu; s_ready
// (std::atomic, internal RAM) is set after both exist.  s_no_memory (std::atomic, internal RAM) is written by the
// cluplug task and read by any task.

#include "plugins/pcf857x/pcf857x_view.h"

#include <atomic>
#include <cstring>
#include <new>

#include "bsp/board.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "plugins/pcf857x/own_i2c.h"

namespace plugins
{
namespace pcf857x
{
namespace
{

constexpr const char *kTag = "pcf857x";

Published *s_view = nullptr;
StaticSemaphore_t s_mu_buf;
SemaphoreHandle_t s_mu = nullptr;
std::atomic<bool> s_ready{false};
bool s_alloc_failed_logged = false;
std::atomic<uint32_t> s_no_memory{0};

// Allocates the view and its mutex once.  cluplug task.
bool ensure_view()
{
  if (s_view != nullptr)
  {
    return true;
  }
  void *mem = psram::allocate(sizeof(Published), "pcf857x view", kTag);
  note_no_memory(kNoMemoryViewBit, mem == nullptr);
  if (mem == nullptr)
  {
    if (!s_alloc_failed_logged)
    {
      s_alloc_failed_logged = true;
      LOGE(kTag, "view alloc failed (%u B): expanders not shown", static_cast<unsigned>(sizeof(Published)));
    }
    return false;
  }
  s_mu = xSemaphoreCreateMutexStatic(&s_mu_buf);
  s_view = new (mem) Published();
  s_ready.store(true, std::memory_order_release);
  return true;
}

} // namespace

// Atomic read-modify-write on the SRAM mask (CLAUDE.md §2: CAS only in internal RAM).
void note_no_memory(uint8_t bit, bool on)
{
  const uint32_t m = 1u << bit;
  if (on)
  {
    s_no_memory.fetch_or(m, std::memory_order_acq_rel);
  }
  else
  {
    s_no_memory.fetch_and(~m, std::memory_order_acq_rel);
  }
}

// Whole copy under the mutex.
bool publish(const Published &p)
{
  if (!ensure_view())
  {
    return false;
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kPcfViewLockWaitMs));
  if (lock.locked())
  {
    *s_view = p;
  }
  return true;
}

} // namespace pcf857x

namespace
{

// Runs `fn(view)` under the view mutex; false before the first publish or while busy.
template <typename Fn> bool with_view(Fn fn)
{
  if (!pcf857x::s_ready.load(std::memory_order_acquire))
  {
    return false;
  }
  rtos::MutexLock lock(pcf857x::s_mu, pdMS_TO_TICKS(cfg::kPcfViewLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  fn(*pcf857x::s_view);
  return true;
}

} // namespace

// Used slots.
size_t expander_count()
{
  size_t n = 0;
  with_view([&](const pcf857x::Published &v) {
    // Counts the used slots.
    for (bool u : v.used)
    {
      n += u ? 1u : 0u;
    }
  });
  return n;
}

// The index-th used slot.
bool expander_at(size_t index, ExpanderView &out)
{
  bool found = false;
  with_view([&](const pcf857x::Published &v) {
    // Walks the used slots up to `index`.
    size_t k = 0;
    for (uint8_t s = 0; s < pcf857x::kSlots && !found; ++s)
    {
      if (v.used[s] && k++ == index)
      {
        out = v.inst[s];
        found = true;
      }
    }
  });
  return found;
}

// Any bit of the no-memory mask.
bool expander_no_memory()
{
  return pcf857x::s_no_memory.load(std::memory_order_acquire) != 0;
}

// Counted by the plugin at publish.
size_t expander_fault_count()
{
  size_t n = 0;
  with_view([&](const pcf857x::Published &v) {
    // Copies the counter.
    n = v.fault_count;
  });
  return n;
}

// Count of the last check.
size_t expander_binding_issue_count()
{
  size_t n = 0;
  with_view([&](const pcf857x::Published &v) {
    // Copies the counter.
    n = v.issue_count;
  });
  return n;
}

// One kept issue.
bool expander_binding_issue_at(size_t index, BindingIssueView &out)
{
  bool ok = false;
  with_view([&](const pcf857x::Published &v) {
    // Copies the entry when it was kept.
    if (index < v.issue_count && index < cfg::kCluPlugIssueMax)
    {
      out = v.issues[index];
      ok = true;
    }
  });
  return ok;
}

// Board devices sit in slots 0..device_count-1.
const char *board_device_state(uint8_t index)
{
  PcfState state = PcfState::Off;
  with_view([&](const pcf857x::Published &v) {
    // State of the device's slot, when it has one.
    if (index < board::kSpec.device_count && index < pcf857x::kSlots && v.used[index])
    {
      state = v.inst[index].state;
    }
  });
  return pcf_state_name(state);
}

// Buses of the configuration in effect.
size_t own_i2c_count()
{
  size_t n = 0;
  with_view([&](const pcf857x::Published &v) {
    // Copies the counter.
    n = v.bus_count;
  });
  return n;
}

// One bus.
bool own_i2c_at(size_t index, OwnI2cView &out)
{
  bool ok = false;
  with_view([&](const pcf857x::Published &v) {
    // Copies the entry.
    if (index < v.bus_count)
    {
      out = v.buses[index];
      ok = true;
    }
  });
  return ok;
}

// Id comparison over the published buses.
int own_i2c_index(const char *bus_id)
{
  int found = -1;
  with_view([&](const pcf857x::Published &v) {
    // First bus with the id.
    for (uint8_t i = 0; i < v.bus_count && found < 0 && bus_id != nullptr; ++i)
    {
      found = std::strcmp(v.buses[i].id, bus_id) == 0 ? i : -1;
    }
  });
  return found;
}

// Flag for the cluplug task.
void own_i2c_scan_request(uint8_t index)
{
  own_i2c::request_scan(index);
}

// Copy of the scan snapshot of own_i2c.
bool own_i2c_scan_view(uint8_t index, OwnI2cScanView &out)
{
  own_i2c::ScanSnapshot snap;
  if (!own_i2c::scan_snapshot(index, snap))
  {
    return false;
  }
  out.seq = snap.seq;
  out.started_ms = snap.started_ms;
  out.duration_ms = snap.duration_ms;
  out.complete = snap.complete;
  static_assert(sizeof out.found == sizeof snap.found, "scan maps differ");
  std::memcpy(out.found, snap.found, sizeof out.found);
  return true;
}

} // namespace plugins
