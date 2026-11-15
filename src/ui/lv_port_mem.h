#pragma once

// LVGL own memory pool (0.2.14, operator decision 2026-10-14): LVGL uses its builtin TLSF allocator on a PSRAM
// block reserved before lv_init() (cfg::kLvglPoolInitialBytes) and grown in chunks of cfg::kLvglPoolChunkBytes
// (at most cfg::kLvglPoolMaxChunks) by the ui task.  LVGL never touches the shared ESP-IDF PSRAM heap after start,
// so heap walks of other tasks (web pages, core 0) cannot make the ui task wait for the heap lock.
//
// Threads and invariants: LVGL runs only in the ui task (LV_OS_NONE), so the pool needs no lock; reserve() runs
// in ui::start() before lv_init(), service() only in the ui task and never inside an LVGL allocation.  The
// published figures (ui::lvgl_pool(), ui.h) are atomics in internal RAM, readable from any task.  Internal to the
// ui module.

namespace ui
{

// Reserves the initial pool in PSRAM (one heap_caps_malloc).  false = no PSRAM block: LVGL must not start (the
// pool does not fit in internal RAM next to Wi-Fi).  Logs the result.
bool lvgl_pool_reserve();

// Ui task, every cfg::kUiStatusRefreshMs and right before a view switch builds a new view: reads the pool monitor,
// adds a chunk below the low-water mark (a failed one again after cfg::kLvglChunkRetryMs) and
// publishes the figures (ui::lvgl_pool() and the memory page row).
void lvgl_pool_service();

} // namespace ui
