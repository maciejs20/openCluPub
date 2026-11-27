// Tree names of the module elements: parsing on script load and the lookup for other tasks (see
// element_names.h).

#include "grenton/modules/names/element_names.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <atomic>
#include <cstdio>
#include <new>
#include <string_view>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "grenton/grenton.h"
#include "tree_names.h"

namespace grenton
{
namespace
{

constexpr const char *kTag = "clu";

// Named elements of the loaded scripts (PSRAM first, sized to the pairs of that om.lua; nullptr without names), read
// by other tasks under s_mu.  Replaced by the grenton task on every load.
tree_names::Named *s_named = nullptr;
std::size_t s_named_count = 0;
SemaphoreHandle_t s_mu = nullptr;
StaticSemaphore_t s_mu_buf;
// Counters of the published table for the status (written by the grenton task when a table is published).
std::atomic<std::uint16_t> s_stat_named{0};
std::atomic<std::uint16_t> s_stat_issues{0};
// Table built at a load but not yet published because the lock was busy (MD-8), with its count and counters; the
// latest load wins (an older pending table is freed).  `s_pending_set` also covers a pending empty table (nullptr).
// `s_pending_logged` keeps the busy-lock log to one line per pending table.  Grenton task only.
tree_names::Named *s_pending = nullptr;
std::size_t s_pending_count = 0;
bool s_pending_set = false;
std::uint16_t s_pending_named = 0;
std::uint16_t s_pending_issues = 0;
bool s_pending_logged = false;

// Copy of the first `count` rows of `rows` in a block of exactly that size (PSRAM first, listed on the memory page);
// nullptr for none or without memory (logged).  Grenton task.
tree_names::Named *exact_table(const tree_names::Named *rows, std::size_t count)
{
  if (count == 0)
  {
    return nullptr;
  }
  void *mem = psram::allocate(sizeof(tree_names::Named) * count, "tree name table", kTag);
  if (mem == nullptr)
  {
    LOGE(kTag, "tree names alloc failed (%u names): the panel shows symbols instead of OM names",
         static_cast<unsigned>(count));
    return nullptr;
  }
  tree_names::Named *table = new (mem) tree_names::Named[count];
  for (std::size_t i = 0; i < count; ++i)
  {
    table[i] = rows[i];
  }
  return table;
}

// Logs the result of one rebuild: the issues when there are any, otherwise the named count.
void log_names(const tree_names::ParseStats &st, std::size_t named, std::size_t skipped, std::size_t issues)
{
  if (issues > 0)
  {
    LOGW(kTag, "tree names: %u named, malformed %u, conflicts %u, table full %u, elements dropped %u",
         static_cast<unsigned>(named), static_cast<unsigned>(st.malformed), static_cast<unsigned>(st.conflicts),
         static_cast<unsigned>(st.overflow), static_cast<unsigned>(skipped));
  }
  else
  {
    LOGI(kTag, "tree names: %u named", static_cast<unsigned>(named));
  }
}

// Streams om.lua through `om` into a collector writing at most `cap` pairs to `out` (nullptr: only counted); the read
// chunk lives on the grenton task stack.  A read that returns 0 before the end stops the pass (the pairs so far count).
tree_names::ParseStats collect(tftp::Reader &om, tree_names::Entry *out, std::size_t cap)
{
  tree_names::Collector collector(out, cap);
  char chunk[cfg::kGrentonTreeNamesChunkBytes];
  const std::size_t size = om.size();
  std::size_t at = 0;
  while (at < size)
  {
    const std::size_t want = size - at < sizeof chunk ? size - at : sizeof chunk;
    const std::size_t got = om.read(at, reinterpret_cast<std::uint8_t *>(chunk), want);
    if (got == 0)
    {
      break;
    }
    collector.feed(std::string_view(chunk, got));
    at += got;
  }
  collector.finish();
  return collector.stats();
}

// Builds the table of one load: the pairs of `om` and the elements named with them in work tables of this call
// (one row per pair), then the named rows copied into a table of exactly their count.  `named` / `issues` get the
// counters; returns the table (nullptr: no names, or no memory – logged, the counters then stay 0).
tree_names::Named *build_table(tree_names::ElementSource source, void *ctx, tftp::Reader &om, std::size_t &named,
                               std::size_t &issues)
{
  named = 0;
  issues = 0;
  // First pass: the valid pairs (an upper bound of the entries), bounded by the board's object slots.
  const std::size_t valid = collect(om, nullptr, 0).overflow;
  const std::size_t cap = valid < cfg::kGrentonTreeNamesMax ? valid : cfg::kGrentonTreeNamesMax;
  tree_names::ParseStats st;
  std::size_t skipped = 0;
  tree_names::Named *table = nullptr;
  if (cap > 0)
  {
    const psram::Array<tree_names::Entry> pairs = psram::make_array<tree_names::Entry>(cap);
    const psram::Array<tree_names::Named> rows = psram::make_array<tree_names::Named>(cap);
    if (!pairs || !rows)
    {
      LOGE(kTag, "tree names alloc failed (%u names): the panel shows symbols instead of OM names",
           static_cast<unsigned>(cap));
      return nullptr;
    }
    tree_names::Entry *p = new (pairs.get()) tree_names::Entry[cap];
    tree_names::Named *r = new (rows.get()) tree_names::Named[cap];
    st = collect(om, p, cap);
    named = tree_names::name_elements(source, ctx, p, st.count, r, cap, skipped);
    table = exact_table(r, named);
    if (table == nullptr && named > 0)
    {
      named = 0;
      return nullptr;
    }
  }
  issues = st.malformed + st.conflicts + st.overflow + skipped;
  log_names(st, named, skipped, issues);
  return table;
}

// Publishes the pending table: swap under the mutex (the existing wait), then the counters, then the old table is
// freed.  A busy lock keeps it pending for the next pass (logged once).  No-op without a pending table.  Grenton task.
void try_publish_pending()
{
  if (!s_pending_set)
  {
    return;
  }
  tree_names::Named *old = nullptr;
  {
    rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
    if (!lock.locked())
    {
      // Readers hold the lock only for a copy; retry_element_names() tries again on the next pass.
      if (!s_pending_logged)
      {
        LOGW(kTag, "tree names not published: lock busy, retrying");
        s_pending_logged = true;
      }
      return;
    }
    old = s_named;
    s_named = s_pending;
    s_named_count = s_pending_count;
  }
  s_stat_named.store(s_pending_named, std::memory_order_relaxed);
  s_stat_issues.store(s_pending_issues, std::memory_order_relaxed);
  s_pending = nullptr;
  s_pending_count = 0;
  s_pending_set = false;
  psram::release(old);
}

} // namespace

namespace internal
{

// Only the mutex: the tables are allocated per load (publish_element_names), so openClu without a project holds none.
void init_element_names()
{
  if (s_mu == nullptr)
  {
    s_mu = xSemaphoreCreateMutexStatic(&s_mu_buf);
  }
}

// Stages: the table of this load (build_table) becomes the pending one (an older pending table is freed), then
// try_publish_pending swaps it in.  Without scripts or without memory the names are emptied (the table always belongs
// to the scripts loaded now); a busy lock keeps the new table pending until retry_element_names() publishes it.
void publish_element_names(tree_names::ElementSource source, void *ctx, tftp::Reader *om)
{
  std::size_t named = 0;
  std::size_t issues = 0;
  tree_names::Named *table =
      source != nullptr && om != nullptr ? build_table(source, ctx, *om, named, issues) : nullptr;
  psram::release(s_pending);
  s_pending = table;
  s_pending_count = named;
  s_pending_named = static_cast<std::uint16_t>(named > UINT16_MAX ? UINT16_MAX : named);
  s_pending_issues = static_cast<std::uint16_t>(issues > UINT16_MAX ? UINT16_MAX : issues);
  s_pending_set = true;
  s_pending_logged = false;
  try_publish_pending();
}

// The pending table, if any, published on a later pass.
void retry_element_names()
{
  try_publish_pending();
}

} // namespace internal

// Atomic reads, any task.
void element_names_stats(std::uint16_t &named, std::uint16_t &issues)
{
  named = s_stat_named.load(std::memory_order_relaxed);
  issues = s_stat_issues.load(std::memory_order_relaxed);
}

// Lookup under the mutex with the caller's wait; the name is copied before the lock is released (the table is
// replaced by every load).
NameLookup find_element_name(std::uint32_t sn, std::uint8_t class_id, std::uint8_t number, char *out, std::size_t cap,
                             std::uint32_t wait_ms)
{
  if (out != nullptr && cap > 0)
  {
    out[0] = '\0';
  }
  if (s_mu == nullptr)
  {
    return NameLookup::Busy; // the grenton task has not started yet
  }
  rtos::MutexLock lock(s_mu, pdMS_TO_TICKS(wait_ms));
  if (!lock.locked())
  {
    return NameLookup::Busy;
  }
  // nullptr = no names (no scripts loaded, or a table without memory).
  const char *name =
      s_named == nullptr ? nullptr : tree_names::find_named(s_named, s_named_count, sn, class_id, number);
  if (name == nullptr)
  {
    return NameLookup::Missing;
  }
  if (out != nullptr && cap > 0)
  {
    std::snprintf(out, cap, "%s", name);
  }
  return NameLookup::Found;
}

} // namespace grenton
