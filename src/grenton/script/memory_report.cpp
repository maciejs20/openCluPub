// Memory rows of the Lua engine (src/grenton/script/, built only with Lua; engine::publish_memory) for the "Pamięć"
// web page (core/mem_registry, operator 2026-10-13): the object tables and single blocks of the Lua plugins
// (lib/clu/object_table, count x item size) and the Lua heap (use, peak and limit of the budget).  Runs on the grenton
// task, which owns both.  Also the allocator pair of the per-object state (runtime feature cells and event lists,
// object_table blocks such as value_io SlotState): PSRAM first, internal RAM only when PSRAM is exhausted, down to the
// board's script reserve, with the internal bytes counted; the reserve check shared with the Lua heap and the
// allocator of the fixed runtime blocks (slot table, job pool); and the per-object state counter of /api/memory,
// published here and read by any task.

#include "grenton/script/script.h"

#include <esp_heap_caps.h>
#include <esp_memory_utils.h>

#include <atomic>

#include "class_catalog.h"
#include "grenton/grenton.h"
#include "object_table.h"

#include "app/app_config.h"
#include "board_memory.h"
#include "core/mem_registry.h"
#include "core/psram.h"

namespace grenton::internal
{
namespace
{

constexpr const char *kTag = "clu";
// Internal RAM as the heap API sees it (byte-addressable internal memory).
constexpr std::uint32_t kInternalCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
// Owner of the object rows: the Lua object classes of lib/clu/clu_objects and lib/modules/modules_objects.
constexpr const char *kObjectsOwner = "plugins";
// Rows of one report: every table that can hold memory (thermostat, thermostat_settings, scheduler,
// scheduler_settings, calendar, panel sensor, panel button, value_io) plus every block kind object_table counts
// (object_table::kMaxBlockKinds).
constexpr std::size_t kMaxRows = 8 + object_table::kMaxBlockKinds;

// Work arrays of one report (about 1 KB, too large for the task stack): PSRAM, taken on the first report and
// kept for the run.  Grenton task only.
struct ReportWork
{
  object_table::UseStats stats[kMaxRows];
  mem_registry::Row rows[kMaxRows];
};
ReportWork *s_work = nullptr;

// Bytes of per-object blocks that fell back to internal RAM.  Written by the grenton task (the allocator pair);
// a module atomic, so in internal RAM where its read-modify-write works on Xtensa.
std::atomic<std::uint32_t> s_object_internal{0};
// Per-object state bytes of the last publish_memory() (runtime blocks plus object tables).  Grenton task writes,
// any task reads.
std::atomic<std::uint32_t> s_object_bytes{0};

// Size of a block from the internal heap, 0 for a PSRAM block or nullptr.
std::uint32_t internal_size(void *ptr)
{
  if (ptr == nullptr || esp_ptr_external_ram(ptr))
  {
    return 0;
  }
  return static_cast<std::uint32_t>(heap_caps_get_allocated_size(ptr));
}

} // namespace

// Per-object block: PSRAM first; internal RAM (psram::allocate, one log entry for the whole run) only while it leaves
// the board's script reserve free (internal_room, Z-515), else nullptr (the object gets no state block, as without
// memory).  The internal bytes are counted for /api/memory.  Grenton task.
void *object_allocate(std::size_t bytes, const char * /*name*/)
{
  void *ptr = psram::try_allocate(bytes);
  if (ptr == nullptr && internal_room(bytes))
  {
    ptr = psram::allocate(bytes);
  }
  s_object_internal.fetch_add(internal_size(ptr), std::memory_order_relaxed);
  return ptr;
}

// Fixed block of the Lua runtime (object slot table, job pool, jobs, req: answers): PSRAM first, internal RAM only
// while it leaves the script reserve free; listed on the memory page under `name` (a string literal of the runtime).
// Grenton task.
void *runtime_allocate(std::size_t bytes, const char *name)
{
  void *ptr = psram::try_allocate(bytes);
  if (ptr == nullptr && internal_room(bytes))
  {
    ptr = heap_caps_malloc(bytes, kInternalCaps);
  }
  mem_registry::on_alloc(ptr, bytes, name, kTag);
  return ptr;
}

// Frees a block of runtime_allocate() and takes it off the memory page.  Grenton task.
void runtime_release(void *ptr)
{
  psram::release(ptr);
}

// Script memory in internal RAM against the board's reserve (board_model::internal_grant).
bool internal_room(std::size_t bytes)
{
  return board_model::internal_grant(static_cast<std::uint32_t>(heap_caps_get_free_size(kInternalCaps)),
                                     static_cast<std::uint32_t>(bytes), cfg::kLuaReserveInternal);
}

// Frees a block of object_allocate() and takes its internal bytes off the counter.  Grenton task.
void object_release(void *ptr)
{
  s_object_internal.fetch_sub(internal_size(ptr), std::memory_order_relaxed);
  psram::release(ptr);
}

} // namespace grenton::internal

namespace grenton::engine
{

// Object tables as count x item size (plus the index), then the Lua heap with its peak and limit.
void publish_memory()
{
  using namespace internal;
  if (s_work == nullptr)
  {
    s_work = static_cast<ReportWork *>(psram::allocate(sizeof(ReportWork), "memory report", kTag));
    if (s_work == nullptr)
    {
      return;
    }
  }
  // Every board has PSRAM (CLAUDE.md §4 Memory): the plugin objects and the Lua heap are PSRAM rows (a block that
  // fell back to internal RAM is still shown under PSRAM; its bytes are counted in s_object_internal).
  const mem_registry::Mem mem = mem_registry::Mem::Psram;
  const std::size_t n = object_table::collect(s_work->stats, kMaxRows);
  for (std::size_t i = 0; i < n; ++i)
  {
    const object_table::UseStats &st = s_work->stats[i];
    mem_registry::Row &row = s_work->rows[i];
    row = mem_registry::Row{};
    row.name = st.name;
    row.mem = mem;
    row.usage.count = static_cast<std::uint32_t>(st.count);
    row.usage.item_bytes = static_cast<std::uint32_t>(st.item_bytes);
    row.usage.bytes = static_cast<std::uint32_t>(st.count * st.item_bytes + st.index_bytes);
    row.usage.max_count = static_cast<std::uint32_t>(st.max_count);
  }
  mem_registry::replace_owner(kObjectsOwner, s_work->rows, n);
  // Per-object state: the object tables and named blocks above plus the runtime's cells and event lists.
  std::size_t object_bytes = runtime::object_mem_stats().bytes;
  for (std::size_t i = 0; i < n; ++i)
  {
    object_bytes += s_work->rows[i].usage.bytes;
  }
  s_object_bytes.store(static_cast<std::uint32_t>(object_bytes), std::memory_order_relaxed);

  runtime::LuaBudget *budget = script().lua_budget;
  if (budget == nullptr)
  {
    return;
  }
  mem_registry::Usage lua;
  lua.bytes = static_cast<std::uint32_t>(budget->used());
  lua.peak = static_cast<std::uint32_t>(budget->peak());
  lua.limit = static_cast<std::uint32_t>(budget->limit());
  mem_registry::set("lua heap", kTag, mem, lua);
}

} // namespace grenton::engine

namespace grenton
{

// Copy of the per-object state counters.  Any task.
ObjectMemory object_memory()
{
  ObjectMemory out;
  out.bytes = internal::s_object_bytes.load(std::memory_order_relaxed);
  out.internal_bytes = internal::s_object_internal.load(std::memory_order_relaxed);
  return out;
}

} // namespace grenton
