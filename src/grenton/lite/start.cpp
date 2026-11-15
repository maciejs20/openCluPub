// Start of the static engine (src/grenton/lite/, built only without Lua): the glue state, the per-slot arrays of the
// module logic before the grenton task (engine::prepare), the task binding (engine::attach_task) and the output hooks
// of the module logic into the port snapshot (engine::install_hooks).  prepare() runs on the app task before the
// grenton task exists; the rest on the grenton task.

#include "grenton/lite/lite.h"

#include "io8.h"
#include "slot_cap.h"

#include "bsp/board.h"
#include "core/log.h"
#include "core/mem_steps.h"
#include "core/psram.h"
#include "grenton/modules/names/element_names.h"

// The executor's objects are the io8 slots: the board's object slots must fit the module logic's slot table.
static_assert(static_cast<int>(board::kLimits.object_slots) <= grenton::runtime::kVmSlotCap,
              "board object_slots above kVmSlotCap");

namespace grenton::internal
{

namespace
{
constexpr const char *kTag = "clu";
} // namespace

// The one glue state (a function static: built on first use, internal RAM).
LiteState &lite()
{
  static LiteState state;
  return state;
}

} // namespace grenton::internal

namespace grenton::engine
{

// The per-slot DOUT/DIN arrays of the module logic for the board's object slots, with the one-shot warning of a
// failed allocation (the objects then work without timed returns or press timing).  There is no class catalogue: the
// executor knows the classes of the fixed module set itself.  App task, from grenton::start().
void prepare()
{
  using namespace internal;
  namespace io8 = module_logic::io8;
  io8::set_allocator(psram::allocate);
  io8::set_slot_count(static_cast<int>(board::kLimits.object_slots));
  io8::set_alloc_warn([](const char *msg) { LOGW(kTag, "%s", msg); });
  const std::uint32_t mark = mem_steps::begin();
  io8::allocate();
  mem_steps::end("module logic", kTag, mark);
}

// The static engine has no interpreter stack to guard: it runs on the grenton task like every other step.
void attach_task() {}

// The tree-name table and the output hooks of the module logic: every DOUT write and every DIN Inertion byte go to
// the port snapshot (the MQTT mirror, the ESP32 plugin's module filter), the Inertion bytes are cleared at every load.
// Grenton task, at start before the project loads.
void install_hooks()
{
  using namespace internal;
  init_element_names();
  module_logic::io8::set_output_cb(
      [](std::uint32_t sn, std::uint8_t number, std::int32_t level) { update_output_value(sn, number, level); });
  module_logic::io8::set_inertia_cb(
      [](std::uint32_t sn, std::uint8_t number, std::uint8_t byte) { update_din_inertia(sn, number, byte); },
      []() { clear_din_inertia(); });
}

} // namespace grenton::engine
