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
  // Stacks of grenton, logcon, cluplug and cluio in PSRAM (core/task_start); only on a board with the psram
  // feature (every variant has PSRAM).  loopTask, ui, net, mqtt_task and portal are always internal.
  bool psram;
  // Stack of the httpd task in PSRAM (httpd_config_t::task_caps); only on a board with the psram feature.
  // A task with its stack in PSRAM must not map flash (esp_partition_mmap, otadata reads, image verify: the cache and
  // PSRAM are off meanwhile, IDF asserts in spi_flash_disable_interrupts_caches_and_other_cpu) and the web handlers
  // do (self-test, OTA, partition list), so it is false on every board (operator 2026-10-16).
  bool httpd_psram;
  // C-stack guard of the Lua VM on the grenton stack (Z-545, Z-557): a Lua API entry with less than this many bytes
  // left raises "C stack overflow".  0 on a board without the lua feature (no Lua VM, validate_stacks() rule 3).
  uint32_t lua_c_stack_reserve;
};

// Memory placement of a board, decided at compile time from its spec (Features::psram, StackPlan::psram and
// StackPlan::httpd_psram): the allocation helpers (core/psram), the malloc threshold of setup(), the task stacks
// (core/task_start, cfg::kTask*) and the boot memory breakdown (core/mem_steps) read only this.  A board without the
// psram feature has one path: internal RAM by design, no PSRAM attempt, no fallback warning (validate() rule 8 and
// validate_stacks() rule 4 already refuse PSRAM variants and PSRAM stacks there).
struct Placement
{
  bool psram_first;    // blocks are tried in PSRAM first; an internal block is a fallback and is warned about
  bool malloc_extmem;  // plain malloc/new above cfg::kMallocExtmemThreshold goes to PSRAM first
  bool psram_stacks;   // the tasks of StackPlan::psram get their stacks from PSRAM
  bool httpd_psram;    // the httpd stack is in PSRAM
  bool log_boot_steps; // every new boot memory step is logged with the internal free bytes and largest block
};

// Placement of a board with features `f` and stack table `s`: with the psram feature PSRAM first (and the stacks the
// table puts there); without it internal RAM only, and the boot steps are logged (the only RAM of the board, Z-515).
constexpr Placement placement(const Features &f, const StackPlan &s)
{
  return Placement{ f.psram, f.psram, f.psram && s.psram, f.psram && s.httpd_psram, !f.psram };
}

// Longest stretch of the grenton stack between two guard checks: the `require` path from `findfile` to
// `lua_pushlstring` (searchpath 4160 B + luaL_gsub 4176 B + about 100 B, scripts/build/stack_budget.py, Z-557).
// The Lua reserve must be larger.
inline constexpr uint32_t kLuaRequireGapBytes = 4160u + 4176u + 100u;
// Floor of every stack in the table: a sanity bound against a typo (a size in KB instead of bytes); 3 KB is the
// smallest stack in use (logcon of the KC868-A8).  The real per-env margin of each task is checked by
// scripts/build/stack_budget.py.
inline constexpr uint32_t kMinTaskStackBytes = 3u * 1024u;
// Stack of the esp-mqtt client task on a board with MQTT over TLS: the mbedTLS handshake runs on it, and the ESP-IDF
// default of the client is 6 KB as well (validate_stacks() rule 5).
inline constexpr uint32_t kMqttTlsStackBytes = 6u * 1024u;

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
