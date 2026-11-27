// Host side of the Lua Vm of the grenton module (Lua engine, src/grenton/script/, built only with Lua): the callbacks
// the Vm calls into openClu (sleep, pacing and watchdog feed, require of module files, clocks, panic, the Lua heap
// backend, remote calls to another CLU and the module check through the generic helpers, the console) and the opening
// of the Vm with its heap budget, Storage boxes, SETTINGS.USR and the first project load (engine::open).  Grenton
// task only.

#include "grenton/script/script.h"

#include <Arduino.h>
#include <esp_heap_caps.h>

#include <ctime>
#include <sys/time.h>

#include <cstdio>
#include <cstring>
#include <new>

#include "clu/clu.h"

#include "app/app_config.h"
#include "board_memory.h"
#include "bsp/board.h"
#include "bsp/bsp.h"
#include "core/log.h"
#include "core/mem_steps.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "net/net.h"
#include "grenton/clu/files/user_storage.h"
#include "core/uptime.h"

namespace grenton::internal
{

namespace
{
constexpr const char *kTag = "clu";

// Host sleep for Lua (CLU wait): sleeps `ms` in slices of at most cfg::kGrentonLoopMaxMs and feeds the
// watchdog before each slice.  Grenton task only.
void sleep_lua(std::uint32_t ms)
{
  std::uint32_t left = ms;
  while (left > 0)
  {
    const std::uint32_t slice = left > cfg::kGrentonLoopMaxMs ? cfg::kGrentonLoopMaxMs : left;
    supervisor::feed(supervisor::Task::Grenton);
    vTaskDelay(pdMS_TO_TICKS(slice));
    left -= slice;
  }
}

// Hook pacing of the Lua VM (D-31): feeds the grenton watchdog entry and blocks one tick, so a script that runs
// up to the 10 s slice starves neither the task watchdog nor the idle task of core 0.  Grenton task only.
void pace_lua()
{
  supervisor::feed(supervisor::Task::Grenton);
  vTaskDelay(1);
}

// Opens `name` on `volume` of the file store for reading; nullptr when the store is not ready or the file is
// missing.  Grenton task only.
tftp::Reader *open_local(runtime::clu_env::Volume volume, const char *name)
{
  Runtime &rt = runtime();
  if (!rt.files_ok || rt.files == nullptr)
  {
    return nullptr;
  }
  const tftp::Volume vol = volume == runtime::clu_env::Volume::M ? tftp::Volume::M : tftp::Volume::A;
  return rt.files->read_local(vol, name);
}

// require (D-29): true when `name` exists on `volume` of the file store, with its size.  Grenton task only.
bool module_file_size(runtime::clu_env::Volume volume, const char *name, std::size_t &size, void *)
{
  tftp::Reader *reader = open_local(volume, name);
  if (reader == nullptr)
  {
    return false;
  }
  size = reader->size();
  reader->close();
  return true;
}

// require (D-29): copies exactly `size` bytes of `name` on `volume` into `dst`; false on a short or failed
// read.  Grenton task only.
bool module_file_read(runtime::clu_env::Volume volume, const char *name, char *dst, std::size_t size, void *)
{
  tftp::Reader *reader = open_local(volume, name);
  if (reader == nullptr)
  {
    return false;
  }
  std::size_t got = 0;
  // A file that changed size since the size query, or a failed read, ends the loop: the caller reports it.
  while (got < size && reader->size() == size)
  {
    const std::size_t chunk = reader->read(got, reinterpret_cast<std::uint8_t *>(dst) + got, size - got);
    if (chunk == 0)
    {
      break;
    }
    got += chunk;
  }
  reader->close();
  if (got != size)
  {
    // The file existed and opened: a short read is a read error of the project (Z-881), not a missing file.
    runtime().files->note_read_failure();
  }
  return got == size;
}

// openClu's uptime in seconds, reported by the VM as the CLU uptime.
std::uint32_t panel_uptime_s()
{
  return uptime::seconds();
}

// Sets openClu's clock from Lua (CLU time adjust) to `unix_s`; on success records the source (time.source "set") and
// writes the board RTC (feature `rtc`, A-110; confirmed by the operator 2026-10-22).  Grenton task only.
void apply_panel_clock(std::int64_t unix_s)
{
  timeval tv{};
  tv.tv_sec = static_cast<time_t>(unix_s);
  tv.tv_usec = 0;
  if (settimeofday(&tv, nullptr) != 0)
  {
    LOGW(kTag, "SetDateTime: settimeofday failed");
    return;
  }
  net::note_time_set();
  bsp::rtc_store_now();
}

// Lua console output (print) goes to openClu's log at debug level.
void console_log_cb(const char *text)
{
  LOGD("lua", "%s", text);
}

// Lua panic (an error outside any protected call, Z-543): logs the text and restarts with RestartReason::LuaPanic,
// which the crash escalation counts against Grenton (Grenton off after cfg::kCrashPartThreshold in a row).  Grenton
// task.  Grenton never runs in Rescue, the only level that refuses this restart.
void lua_panic_restart(const char *message)
{
  LOGE(kTag, "Lua panic: %s", message);
  supervisor::restart_now(supervisor::RestartReason::LuaPanic);
}

// Lua heap backend in PSRAM: allocate.  Deliberately no SRAM fallback: the 2 MB Lua heap budget
// must not compete with the firmware SRAM (Z-31).
void *psram_allocate(std::size_t n)
{
  return psram::try_allocate(n);
}

// Lua heap backend in PSRAM: reallocate.  No SRAM fallback for the same reason as psram_allocate.
void *psram_reallocate(void *ptr, std::size_t n)
{
  return psram::try_reallocate(ptr, n);
}

// Lua heap backend: frees a block of either heap.
void heap_release(void *ptr)
{
  heap_caps_free(ptr);
}

// VM callback of a remote call to another CLU (UDPs_SendReq): the generic send of proto/udp/remote_send.cpp with the
// QoS of the CLU object.  Grenton task only.
bool send_remote_req(std::uint32_t ip, std::uint32_t session, const char *body, void *)
{
  return send_remote_call(ip, session, body, clu_objects::clu::qos());
}

// VM callback: the module list check of modules/catalog.cpp.  Grenton task only.
bool module_is_known(std::uint32_t sn, std::uint32_t hw, void *)
{
  return module_on_list(sn, hw);
}

// Logs once, after the first load of the scripts, the inputs of board_model::fit_object_slots(): internal free,
// per-object state bytes (object-state counter / objects) and the object count.  Grenton task, at start.
void log_memory_after_load(const runtime::Vm &vm)
{
  const std::uint32_t objects = static_cast<std::uint32_t>(vm.object_count());
  const grenton::ObjectMemory mem = grenton::object_memory();
  LOGI(kTag, "mem: after load internal free %u B, per object %u B, objects %u",
       static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
       static_cast<unsigned>(board_model::per_object_bytes(mem.bytes, objects)), static_cast<unsigned>(objects));
}

} // namespace

// Watchdog feed called by the VM while the scripts load and before every timer step it catches up.
// Grenton task only.
void feed_lua_load()
{
  supervisor::feed(supervisor::Task::Grenton);
}

} // namespace grenton::internal

namespace grenton::engine
{

// Opens the Lua VM in PSRAM (one block with the loop buffers, LuaBlock) with its heap budget and host callbacks, loads
// the Storage boxes and the configured scripts; on failure leaves the engine state null with the dashboard note.
// Grenton task, at start.
void open()
{
  using namespace internal;
  Runtime &rt = internal::runtime();
  ScriptState &s = script();
  std::uint32_t mark = mem_steps::begin();
  void *lua_mem = psram::allocate(sizeof(LuaBlock), "lua_vm", kTag);
  if (lua_mem == nullptr)
  {
    std::snprintf(rt.lua_note, sizeof rt.lua_note, "%s", "brak pamięci interpretera");
    s.interpreter_failed = true;
    LOGE(kTag, "lua vm alloc failed");
  }
  else
  {
    auto *block = new (lua_mem) LuaBlock();
    runtime::Vm *vm = &block->vm;
    // The slot table grows up to the board limit (the CLU maxObjects 400).
    vm->set_object_slots(static_cast<int>(board::kLimits.object_slots));
    // The coroutine pool holds the board's limit (256 = the CLU's CFG_L_SYSTEM_MAX_COROUTINES with PSRAM, Z-514).
    vm->set_max_coroutines(cfg::kGrentonMaxCoroutines);
    // The req: answer queue holds the board's number of answer slots.
    vm->set_req_answer_slots(cfg::kGrentonReqAnswerSlots);
    // The Lua heap lives in PSRAM only (every board has PSRAM, 0.3.37); a board whose PSRAM did not come up gets no
    // block, so the scripts do not load and the board check reports the missing PSRAM.
    runtime::HeapBackend backend;
    backend.allocate = psram_allocate;
    backend.reallocate = psram_reallocate;
    backend.release = heap_release;
    static runtime::LuaBudget lua_budget(backend, cfg::kGrentonLuaHeapMaxBytes);
    s.lua_budget = &lua_budget;
    runtime::Vm::set_panic_hook(&lua_panic_restart);
    if (!vm->open(&runtime::LuaBudget::alloc, &lua_budget))
    {
      block->~LuaBlock();
      psram::release(lua_mem);
      std::snprintf(rt.lua_note, sizeof rt.lua_note, "%s", "brak pamięci interpretera");
      s.interpreter_failed = true;
      LOGE(kTag, "lua state alloc failed");
    }
    else
    {
      vm->set_runtime(firmware_text(), panel_uptime_s, panel_epoch);
      vm->set_host(host_now_ms, sleep_lua, cfg::kGrentonWaitNoYieldMaxMs);
      vm->set_time_adjust(apply_panel_clock);
      vm->set_time_config(store_time_config);
      // The runtime pool is bounded by the CLU's 256 coroutines (Z-514).
      static_assert(cfg::kGrentonMaxCoroutines <= 256, "coroutine pool of the runtime");
      vm->set_slice_limit(cfg::kGrentonLuaSliceMs);
      vm->set_event_pass(cfg::kGrentonLuaEventsPerPass, cfg::kGrentonLuaEventPassMs);
      vm->set_client_report_max(cfg::kGrentonClientReportMaxBytes);
      vm->set_remote(&send_remote_req, nullptr);
      vm->set_module_known(&module_is_known, nullptr);
      vm->set_module_files(&module_file_size, &module_file_read, nullptr);
      vm->set_config_check(&config_txt_opens, &bad_main_at_init, nullptr);
      vm->set_pace(&pace_lua, cfg::kGrentonLuaPaceMs);
      install_clu_log(*vm);
      vm->set_telnet(&rt.telnet);
      vm->set_console(console_log_cb);
      s.lua = vm;
      s.block = block;
      rt.lua_ready = true;
      apply_settings();
      mem_steps::end("lua state", kTag, mark);
      LOGI(kTag, "lua vm ready");
      mark = mem_steps::begin();
      load_user_storage();
      start_object_settings(static_cast<std::uint32_t>(millis()));
      mem_steps::end("storage", kTag, mark);
      supervisor::mark(supervisor::Task::Grenton, supervisor::Stage::GrentonLuaLoad);
      if constexpr (kGateBuild)
      {
        if (gate_mode())
        {
          note_gate_start(true);
        }
      }
      mark = mem_steps::begin();
      load_configured_scripts(*vm);
      mem_steps::end("scripts", kTag, mark);
      log_memory_after_load(*vm);
      note_emergency_state(static_cast<std::uint32_t>(millis()));
    }
  }
}

} // namespace grenton::engine
