// LVGL own memory pool (lv_port_mem.h): the initial PSRAM reservation handed to lv_mem_init() through
// LV_MEM_POOL_ALLOC, the growth by chunks (lv_mem_add_pool) and the published pool figures.  The growth decision
// is in lib/ui/ui_lvgl_pool (native tests).

#include "ui/lv_port_mem.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <lvgl.h>

#include <atomic>

#include "app/app_config.h"
#include "core/log.h"
#include "core/mem_registry.h"
#include "core/psram.h"
#include "lv_port_mem_pool.h"
#include "lvgl_pool.h"
#include "ui/ui.h"

static_assert(cfg::kLvglPoolInitialBytes == LV_MEM_SIZE,
              "LV_MEM_SIZE in lv_conf.h must equal cfg::kLvglPoolInitialBytes");

namespace
{
constexpr const char *kTag = "ui";
// PSRAM: the display feature needs a board with PSRAM (validate() rule 8).
constexpr uint32_t kPoolCaps = psram::kCaps;
static_assert(psram::kEnabled, "lv_port_mem: the LVGL pool needs PSRAM");
constexpr lvgl_pool::Limits kLimits{cfg::kLvglPoolLowWaterBytes, cfg::kLvglPoolChunkBytes, cfg::kLvglPoolMaxChunks,
                                    cfg::kLvglChunkRetryMs};

// Initial pool block (ui start only) and the chunk count; written by the ui task only.
void *s_initial = nullptr;
uint8_t s_chunks = 0;
bool s_limit_logged = false; // the chunk limit is logged once per run
bool s_chunk_failed = false;   // the last chunk allocation failed; retried after cfg::kLvglChunkRetryMs
uint32_t s_chunk_failed_ms = 0; // millis() of that failure
bool s_fail_logged = false;     // a failure is logged once until a chunk is added again

// Published figures: written by the ui task (load/store only, internal RAM), read by any task.
std::atomic<uint32_t> s_total{0};
std::atomic<uint32_t> s_used{0};
std::atomic<uint32_t> s_peak{0};
std::atomic<uint32_t> s_free_biggest{0};
std::atomic<uint8_t> s_frag_pct{0};
std::atomic<uint8_t> s_chunks_pub{0};
std::atomic<bool> s_at_limit{false};
std::atomic<bool> s_chunk_failed_pub{false};

// Adds one chunk from PSRAM to the LVGL pool.  Ui task, outside any LVGL allocation.  A failure (no PSRAM block
// or TLSF refused it) is logged once and retried after cfg::kLvglChunkRetryMs; a success clears it.
void add_chunk()
{
  void *mem = heap_caps_malloc(cfg::kLvglPoolChunkBytes, kPoolCaps);
  if (mem != nullptr && lv_mem_add_pool(mem, cfg::kLvglPoolChunkBytes) != nullptr)
  {
    ++s_chunks;
    if (s_chunk_failed)
    {
      s_chunk_failed = false;
      s_fail_logged = false;
    }
    LOGI(kTag, "LVGL pool: chunk %u/%u added (%u B), total %u B", static_cast<unsigned>(s_chunks),
         static_cast<unsigned>(cfg::kLvglPoolMaxChunks), static_cast<unsigned>(cfg::kLvglPoolChunkBytes),
         static_cast<unsigned>(lvgl_pool::total_bytes(cfg::kLvglPoolInitialBytes, cfg::kLvglPoolChunkBytes,
                                                       s_chunks)));
    return;
  }
  heap_caps_free(mem);
  s_chunk_failed = true;
  s_chunk_failed_ms = millis();
  if (!s_fail_logged)
  {
    s_fail_logged = true;
    LOGE(kTag, "LVGL pool: chunk of %u B not added (%s), retry every %u ms",
         static_cast<unsigned>(cfg::kLvglPoolChunkBytes), mem == nullptr ? "no PSRAM block" : "pool refused",
         static_cast<unsigned>(cfg::kLvglChunkRetryMs));
  }
}

// Copies the monitor figures to the published atomics and the memory page row (PSRAM, peak and limit).
void publish(const lv_mem_monitor_t &mon)
{
  s_total.store(static_cast<uint32_t>(mon.total_size), std::memory_order_relaxed);
  s_used.store(static_cast<uint32_t>(mon.total_size - mon.free_size), std::memory_order_relaxed);
  s_peak.store(static_cast<uint32_t>(mon.max_used), std::memory_order_relaxed);
  s_free_biggest.store(static_cast<uint32_t>(mon.free_biggest_size), std::memory_order_relaxed);
  s_frag_pct.store(mon.frag_pct, std::memory_order_relaxed);
  s_chunks_pub.store(s_chunks, std::memory_order_relaxed);
  s_chunk_failed_pub.store(s_chunk_failed, std::memory_order_relaxed);
  mem_registry::Usage row;
  row.bytes = lvgl_pool::total_bytes(cfg::kLvglPoolInitialBytes, cfg::kLvglPoolChunkBytes, s_chunks);
  row.count = static_cast<uint32_t>(1u + s_chunks);
  row.peak = static_cast<uint32_t>(mon.max_used);
  row.limit = lvgl_pool::total_bytes(cfg::kLvglPoolInitialBytes, cfg::kLvglPoolChunkBytes, cfg::kLvglPoolMaxChunks);
  mem_registry::set("lvgl pool", kTag, mem_registry::Mem::Psram, row);
}
} // namespace

namespace ui
{

// One PSRAM block for the initial pool; no internal RAM fallback (256 KB would starve Wi-Fi and DMA).
bool lvgl_pool_reserve()
{
  s_initial = heap_caps_malloc(cfg::kLvglPoolInitialBytes, kPoolCaps);
  if (s_initial == nullptr)
  {
    LOGE(kTag, "LVGL pool: no PSRAM block of %u B - screen not started",
         static_cast<unsigned>(cfg::kLvglPoolInitialBytes));
    return false;
  }
  LOGI(kTag, "LVGL pool: %u B reserved in PSRAM", static_cast<unsigned>(cfg::kLvglPoolInitialBytes));
  return true;
}

// Monitor walk of the LVGL pools (own TLSF, no ESP-IDF heap lock), growth step, publication.
void lvgl_pool_service()
{
  lv_mem_monitor_t mon;
  lv_mem_monitor(&mon);
  const lvgl_pool::ChunkFailure failure{s_chunk_failed, millis() - s_chunk_failed_ms};
  switch (lvgl_pool::next_step(static_cast<uint32_t>(mon.free_size), s_chunks, kLimits, failure))
  {
  case lvgl_pool::Step::AddChunk:
    add_chunk();
    lv_mem_monitor(&mon); // figures after the growth
    break;
  case lvgl_pool::Step::AtLimit:
    if (!s_limit_logged)
    {
      s_limit_logged = true;
      s_at_limit.store(true, std::memory_order_relaxed);
      LOGW(kTag, "LVGL pool: %u chunks added, free %u B below the low-water mark",
           static_cast<unsigned>(s_chunks), static_cast<unsigned>(mon.free_size));
    }
    break;
  case lvgl_pool::Step::Wait:
  case lvgl_pool::Step::None:
    break;
  }
  publish(mon);
}

// Snapshot of the published figures.
LvglPool lvgl_pool()
{
  LvglPool p;
  p.total = s_total.load(std::memory_order_relaxed);
  p.used = s_used.load(std::memory_order_relaxed);
  p.peak = s_peak.load(std::memory_order_relaxed);
  p.free_biggest = s_free_biggest.load(std::memory_order_relaxed);
  p.frag_pct = s_frag_pct.load(std::memory_order_relaxed);
  p.chunks = s_chunks_pub.load(std::memory_order_relaxed);
  p.max_chunks = cfg::kLvglPoolMaxChunks;
  p.at_limit = s_at_limit.load(std::memory_order_relaxed);
  p.chunk_failed = s_chunk_failed_pub.load(std::memory_order_relaxed);
  return p;
}

} // namespace ui

// LV_MEM_POOL_ALLOC: hands the block reserved by lvgl_pool_reserve() to lv_mem_init() (ui start, once).
extern "C" void *lv_port_mem_pool_alloc(size_t bytes)
{
  LV_UNUSED(bytes); // always LV_MEM_SIZE (static_assert above)
  return s_initial;
}
