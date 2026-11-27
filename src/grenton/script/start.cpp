// Start of the Lua engine (src/grenton/script/, built only with Lua): the engine state, the crash test of the boot
// reset for the GATE start cause, the checks of the board limits
// against the Vm capacities, the allocators and the class catalogue before the grenton task (engine::prepare), the
// Lua C stack guard of the task (engine::attach_task) and the hooks of the module and SmartPanel objects
// (engine::install_hooks).  prepare() runs on the app task before the grenton task exists; the rest on the grenton
// task.

#include "grenton/script/script.h"

#include <Arduino.h>
#include <esp_system.h>

#include <cstdint>

#include "class_catalog.h"
#include "lua_stack_guard.h"
#include "lua_unwind.h"
#include "object_table.h"

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/mem_steps.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "grenton/modules/names/element_names.h"
#include "grenton/script/smartpanel/panel_hooks.h"

// The board's object slots must fit the Vm slot table (the CLU maxObjects 400 stays the upper bound, Z-514).
static_assert(static_cast<int>(board::kLimits.object_slots) <= grenton::runtime::kVmSlotCap,
              "board object_slots above kVmSlotCap");

namespace grenton::internal
{

namespace
{
constexpr const char *kTag = "clu";
} // namespace

// A panic or watchdog reset counts as a crash (the GATE start cause of both GATE identities).
bool boot_after_crash()
{
  switch (supervisor::reset_reason())
  {
  case ESP_RST_PANIC:
  case ESP_RST_INT_WDT:
  case ESP_RST_TASK_WDT:
  case ESP_RST_WDT:
    return true;
  default:
    return false;
  }
}

// The one engine state (a function static: built on first use, internal RAM).
ScriptState &script()
{
  static ScriptState state;
  return state;
}

} // namespace grenton::internal

namespace grenton::engine
{

// The module object allocators and limits (not in a gatealarm image), the per-object and runtime allocators, the class
// catalogue of the identity (logged when a registration failed) and the SmartPanel snapshot mutex and input queue.
void prepare()
{
  using namespace internal;
  // Module object allocators first: register_plugin() then puts their arrays in PSRAM (Z-117, Z-121).
  if constexpr (kModuleObjects)
  {
    prepare_module_objects();
  }
  // On-demand object memory of the Lua plugins (thermostat, calendar, SmartPanel, value_io, Storage,
  // PANEL FreeDraw): each object takes its PSRAM block at OBJECT:new and frees it on reload.
  // The runtime's feature cells and event lists take the same pair (internal bytes counted for /api/memory).
  object_table::set_allocator(object_allocate, object_release);
  runtime::set_object_allocator(object_allocate, object_release);
  // The fixed blocks of the Lua runtime (object slot table, job pool) under the same script reserve (Z-515).
  runtime::set_runtime_allocator(runtime_allocate, runtime_release);

  // The class table is allocated by the first registration below: PSRAM, listed on the memory page (0.2.7).
  runtime::set_class_allocator([](std::size_t n) -> void * { return psram::allocate(n, "class catalogue", kTag); });
  // CLU mode registers the CLU class set (classes_clu.cpp); GATE MODBUS mode only the GATE classes (src/grenton/
  // script/gate/, built with RS485 and Modbus); the gatealarm image only the GATE ALARM classes (gate_alarm/).
  // Boot memory step (mem_steps, Z-515): the class catalogue and the per-slot arrays of the registrations.
  std::uint32_t mark = mem_steps::begin();
  bool registered = false;
  if constexpr (kGateAlarm)
  {
    // The gatealarm image has only the GATE ALARM class set (gate_alarm/), never the CLU one.
    registered = register_gate_alarm_classes();
  }
  else if constexpr (kGateAvailable)
  {
    registered = gate_mode() ? register_gate_classes() : register_clu_classes();
  }
  else
  {
    registered = register_clu_classes();
  }
  mem_steps::end("class catalogue", kTag, mark);
  if (!registered)
  {
    LOGW(kTag, "plugin registry incomplete");
  }
  // SmartPanel snapshot mutex and input queue (static buffers; the snapshot PSRAM is allocated by the task).
  if constexpr (board::kFeatures.smartpanel)
  {
    panel_hooks::start();
  }
}

// Lua runs only on the grenton task: guard its stack (the lowest address is the stack start, the stack grows down).
void attach_task()
{
  const auto low = reinterpret_cast<std::uintptr_t>(pxTaskGetStackStart(nullptr));
  lua_stack_guard::set_bounds(low, low + cfg::kTaskGrenton.stack_bytes, cfg::kLuaCStackReserve);
  // Raise only on a thread that has a handler (a coroutine before its resume has none, RT-2).
  lua_stack_guard::set_unwind_probe(&runtime::lua_can_unwind);
}

// Installs the hooks the SmartPanel and module objects call into the panel (and creates the element tree-name table):
// the SmartPanel snapshot and hooks (panel_hooks.h, on a board with the feature), the DOUT, Inertion and AnalogOUT
// callbacks of the port snapshot.  Grenton task, at start before the scripts load.
void install_hooks()
{
  using namespace internal;
  if constexpr (board::kFeatures.smartpanel)
  {
    panel_hooks::init();
  }
  init_element_names();
  if constexpr (board::kFeatures.smartpanel)
  {
    panel_hooks::register_hooks(host_now_ms);
  }
  if constexpr (kModuleObjects)
  {
    install_module_hooks();
  }
}

} // namespace grenton::engine
