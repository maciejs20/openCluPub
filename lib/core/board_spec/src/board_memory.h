#pragma once

// Memory regime of a board: whether a module variant has PSRAM, the type of the per-board task stack table
// (StackPlan; the values live in each board spec, the checks in board_validate.h), the internal-RAM grant of the script
// memory against its reserve, and the object-slot fit used to set the final slot limit of a board from the logged
// boot numbers, and the memory placement of the board (Placement).
// Pure constexpr types and functions: used by the board specs, app_config.h (cfg::kTask*), the allocation helpers,
// the grenton boot log and the native tests.  Call from any task.

#include <cstdint>

#include "board_types.h"

namespace board_model
{

// True when the variant has PSRAM (any type).
constexpr bool has_psram(const Variant &v)
{
  return v.psram != PsramType::None;
}

// Task stacks of a board: every stack whose size or placement is a board fact, plus the C-stack guard reserve of the
// Lua VM.  Each board spec defines one `kStacks` (src/bsp/boards/<board>/board_spec.h), checked by validate_stacks()
// in board_validate.h; app_config.h (cfg::kTask*) and scripts/build/stack_budget.py read it.  Sizes in bytes.
struct StackPlan
{
  uint32_t grenton;
  uint32_t httpd;
  uint32_t loop_task;
  uint32_t logcon;
  uint32_t cluplug;
  uint32_t cluio;
  // Stack of the esp-mqtt client task (mqtt_task, created by the client while MQTT is on, always internal RAM); at
  // least kMqttTlsStackBytes on a board with the mqtt_tls feature (the TLS handshake runs on it, rule 5).
  uint32_t mqtt_client;
  // Stack of the tfbus task (the TF-Bus module link, docs/tfbus-spec.md §5.2): always internal RAM, because it is the
  // reply latency path and a PSRAM stack must not map flash (check_flash_map); the same on every board (G8).
  uint32_t tfbus;
  // Stack of the portal task (the startupPortal HTTP exchange off the net task, Z-853, 0.5.26): name resolution,
  // esp_http_client and the JSON check of the answer; always internal RAM (Z-878): its TCP connect asserts in lwIP
  // when the calling task's stack is in PSRAM.
  uint32_t portal;
  // Stacks of grenton, logcon, cluplug, cluio and mqttio in PSRAM (core/task_start).  loopTask, ui, net, mqtt_task,
  // portal and flash_io are always internal.
  bool psram;
  // Stack of the grenton (clu) task alone in PSRAM, the others as `psram` says (op. 2026-12-04, Z-1014: on the
  // KC868-A8 only the clu stack moves; its LittleFS and NVS calls go through the flash I/O task of espPlatform,
  // platform/docs/contract.md §32).  Redundant, but allowed, with `psram` true.
  bool grenton_psram;
  // Stack of the httpd task in PSRAM (httpd_config_t::task_caps).
  // A task with its stack in PSRAM must not map flash (esp_partition_mmap, otadata reads, image verify: the cache and
  // PSRAM are off meanwhile, IDF asserts in spi_flash_disable_interrupts_caches_and_other_cpu) and the web handlers
  // do (self-test, OTA, partition list), so it is false on every board (operator 2026-10-16).
  bool httpd_psram;
  // C-stack guard of the Lua VM on the grenton stack (Z-545, Z-557): a Lua API entry with less than this many bytes
  // left raises "C stack overflow".  0 on a board without the lua feature (no Lua VM, validate_stacks() rule 3).
  uint32_t lua_c_stack_reserve;
  // Plain malloc/new above this many bytes goes to PSRAM first (heap_caps_malloc_extmem_enable, cfg::
  // kMallocExtmemThreshold); a request of exactly this size stays internal.  Within kMinMallocExtmemThreshold..
  // kMaxMallocExtmemThreshold (validate_stacks() rule 6).  1024 on the S3 boards, 512 on the KC868-A8 (op. 2026-12-04,
  // Z-1014).
  uint32_t malloc_extmem_threshold;
};

// Memory placement of a board, decided at compile time from its stack table (StackPlan::psram,
// StackPlan::grenton_psram and StackPlan::httpd_psram): the allocation helpers (core/psram), the task stacks
// (core/task_start, cfg::kTask*) and the boot memory breakdown (core/mem_steps) read only this.  Every openClu board
// has PSRAM (op. 2026-12-01, Z-995; validate() rule 8), so blocks always go to PSRAM first; psram_first and
// log_boot_steps stay because the espPlatform contract reads them (platform/docs/contract.md, board::kPlacement).
struct Placement
{
  bool psram_first;    // blocks are tried in PSRAM first; an internal block is a fallback and is warned about
  bool psram_stacks;   // at least one task stack is in PSRAM (cfg::kPsramStacks, read by espPlatform core/task_start)
  bool task_stacks;    // the tasks of StackPlan::psram (logcon, cluplug, cluio, mqttio) get their stacks from PSRAM
  bool httpd_psram;    // the httpd stack is in PSRAM
  bool log_boot_steps; // every new boot memory step is logged with the internal free bytes and largest block
};

// Placement of a board with stack table `s`: PSRAM first, the stacks the table puts in PSRAM, no boot step log.
// The grenton stack is in PSRAM when `psram_stacks` is true: either flag of the table puts it there.
constexpr Placement placement(const StackPlan &s)
{
  return Placement{ true, s.psram || s.grenton_psram, s.psram, s.httpd_psram, false };
}

// Longest stretch of the grenton stack between two guard checks: the `require` path from `findfile` to
// `lua_pushlstring` (searchpath 4160 B + luaL_gsub 4176 B + about 100 B, scripts/build/stack_budget.py, Z-557).
// The Lua reserve must be larger.
inline constexpr uint32_t kLuaRequireGapBytes = 4160u + 4176u + 100u;
// Floor of every stack in the table: a sanity bound against a typo (a size in KB instead of bytes); 3 KB was the
// smallest stack in use (logcon of the KC868-A8 LITE image until 1.36.0), the smallest today is 4 KB.  The real per-env
// margin of each task is checked by scripts/build/stack_budget.py.
inline constexpr uint32_t kMinTaskStackBytes = 3u * 1024u;
// Stack of the esp-mqtt client task on a board with MQTT over TLS: the mbedTLS handshake runs on it, and the ESP-IDF
// default of the client is 6 KB as well (validate_stacks() rule 5).
inline constexpr uint32_t kMqttTlsStackBytes = 6u * 1024u;
// Lowest malloc PSRAM threshold a board may set: the audit of Z-1014 (2026-12-04) covered the plain allocations of
// 513-1024 B that run on an image (none is touched by an ISR that runs with the cache off, by DMA or inside a flash
// write window); a smaller threshold needs a new audit.
inline constexpr uint32_t kMinMallocExtmemThreshold = 512u;
// Highest malloc PSRAM threshold: the SDK default CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL (4096) of both SDK packages.
inline constexpr uint32_t kMaxMallocExtmemThreshold = 4096u;

// True when `request` bytes may come from internal RAM that has `free_bytes` free now and must keep `reserve` free
// (the Lua heap and the per-object state of the script when PSRAM has no block, Limits::script_reserve_internal):
// `free_bytes - request >= reserve`.  A zero request is always granted.
constexpr bool internal_grant(uint32_t free_bytes, uint32_t request, uint32_t reserve)
{
  return request == 0 || (free_bytes >= reserve && free_bytes - reserve >= request);
}

// Bytes of per-object state per object: `total_bytes` of the object-state counter divided by `objects`, rounded up;
// 0 without objects.
constexpr uint32_t per_object_bytes(uint32_t total_bytes, uint32_t objects)
{
  return objects == 0 ? 0u : (total_bytes + objects - 1u) / objects;
}

// Object slots that fit: floor((free_after_load - reserve) / bytes_per_object) + current_objects.  No room beyond
// the reserve, or no per-object figure (0), gives just `current_objects`.
constexpr uint32_t fit_object_slots(uint32_t free_after_load, uint32_t reserve, uint32_t bytes_per_object,
                                    uint32_t current_objects)
{
  if (bytes_per_object == 0 || free_after_load <= reserve)
  {
    return current_objects;
  }
  return (free_after_load - reserve) / bytes_per_object + current_objects;
}

} // namespace board_model
