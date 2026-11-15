// Start of the Lua engine (src/grenton/script/, built only with Lua): the engine state, the checks of the board limits
// against the Vm capacities, the allocators and the class catalogue before the grenton task (engine::prepare), the
// Lua C stack guard of the task (engine::attach_task) and the hooks of the module and SmartPanel objects
// (engine::install_hooks).  prepare() runs on the app task before the grenton task exists; the rest on the grenton
// task.

#include "grenton/script/script.h"

#include <Arduino.h>

#include <cstdint>

#include "class_catalog.h"
#include "clu_registry.h"
#include "io_din8/io_din8.h"
#include "lua_stack_guard.h"
#include "lua_unwind.h"
#include "object_table.h"
#include "smartpanel_objects.h"
#include "value_io/value_io.h"

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/mem_steps.h"
#include "core/psram.h"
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

// The one engine state (a function static: built on first use, internal RAM).
ScriptState &script()
{
  static ScriptState state;
  return state;
}

} // namespace grenton::internal

namespace grenton::engine
{

// The module object allocators and limits, the per-object and runtime allocators, the class catalogue of the identity
// (logged when a registration failed) and the SmartPanel snapshot mutex and input queue.
void prepare()
{
  using namespace internal;
  // Inject the PSRAM allocator hooks before register_plugin() so arrays land in PSRAM (Z-117, Z-121).
  modules_objects::io_din8::set_io_allocator(psram::allocate);
  // The per-slot DOUT/DIN arrays hold the board's object slots (kVmSlotCap stays the CLU upper bound).
  modules_objects::io_din8::set_io_slot_count(static_cast<int>(board::kLimits.object_slots));
  // Inject the one-shot warning log for DOUT/DIN allocation failures (Z-117, Z-121).
  modules_objects::io_din8::set_io_alloc_warn(
      [](const char *msg) { LOGW(kTag, "%s", msg); });
  // On-demand object memory of the Lua plugins (thermostat, calendar, SmartPanel, value_io, Storage,
  // PANEL FreeDraw): each object takes its PSRAM block at OBJECT:new and frees it on reload.
  // The runtime's feature cells and event lists take the same pair (internal bytes counted for /api/memory).
  object_table::set_allocator(object_allocate, object_release);
  runtime::set_object_allocator(object_allocate, object_release);
  // The fixed blocks of the Lua runtime (object slot table, job pool) under the same script reserve (Z-515).
  runtime::set_runtime_allocator(runtime_allocate, runtime_release);
  // Warning when an analog or 1-Wire object gets no state block (once per script load).
  modules_objects::value_io::set_alloc_warn(
      [](const char *msg) { LOGW(kTag, "%s", msg); });

  // The class table is allocated by the first registration below: PSRAM, listed on the memory page (0.2.7).
  runtime::set_class_allocator([](std::size_t n) -> void * { return psram::allocate(n, "class catalogue", kTag); });
  // The SmartPanel class catalogue (PANEL, PANEL_PAGE, PANEL_BUTTON, sensors) is registered on every board: the CLU
  // knows these classes even when its SmartPanel module is off the bus, so a project with PANEL objects loads with
  // the module object Connected = false (A-10).  Only the panel hooks (screen, input, snapshot) need the feature.
  // GATE mode registers only the GATE classes (src/grenton/script/gate/, built with RS485 and Modbus).
  static constexpr clu_registry::Registration kExtra[] = {smartpanel::register_plugin};
  // Boot memory step (mem_steps, Z-515): the class catalogue and the per-slot arrays of the registrations.
  std::uint32_t mark = mem_steps::begin();
  bool registered = false;
  if constexpr (kGateAvailable)
  {
    registered = gate_mode() ? register_gate_classes()
                             : clu_registry::register_all(kExtra, sizeof kExtra / sizeof kExtra[0]);
  }
  else
  {
    registered = clu_registry::register_all(kExtra, sizeof kExtra / sizeof kExtra[0]);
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
  // Inject the DOUT-change callback before scripts are loaded so the snapshot is
  // kept up to date from the first Lua write onwards.
  modules_objects::io_din8::set_dout_change_cb(
      [](std::uint32_t sn, std::uint8_t port_index, std::int32_t value)
      {
        grenton::internal::update_output_value(sn, port_index, value);
      });
  // The Inertion bytes of the DIN objects for the ESP32 plugin's module filter, cleared at every Lua load.
  modules_objects::io_din8::set_din_inertia_cb(
      [](std::uint32_t sn, std::uint8_t din_number, std::uint8_t byte)
      {
        grenton::internal::update_din_inertia(sn, din_number, byte);
      },
      []()
      {
        grenton::internal::clear_din_inertia();
      });
  // The same for the AnalogOUT values (value channels of the aout ports).
  modules_objects::value_io::set_analog_out_cb(
      [](std::uint32_t sn, std::uint8_t number, double volts)
      {
        grenton::internal::update_output_level(sn, number, volts);
      });
}

} // namespace grenton::engine
