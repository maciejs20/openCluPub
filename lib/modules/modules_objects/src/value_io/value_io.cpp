// value_io plugin: registration, the per-slot state of the value objects and the class 12 variant.
// See value_io.h.  grenton task only.

// <climits> before lua.hpp: luaconf.h needs LLONG_MAX to pick the 64-bit lua_Integer.
#include <climits>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <new>

#include "lua.hpp"

#include "value_io/value_io.h"

#include "value_io/internal.h"

#include "event_plan.h"
#include "lua_host/lua_feature_host.h"

#include "class_catalog.h"
#include "object_table.h"

namespace modules_objects::value_io
{
namespace detail
{
namespace
{

// Hardware types of the module objects whose class 12 objects get another table (module_2_0_*.h kTypeId).
constexpr std::uint8_t kHwAnalogDin = 0x19;
constexpr std::uint8_t kHwIoModuleDin8 = 0x1e;
constexpr std::uint8_t kHwDigitalInputMini = 0x37;

// Fields of the value objects: one block per object, created by its OBJECT:new and freed on script reload
// (on-demand rule, operator 2026-10-13).  Written and read by the grenton task only.
object_table::ObjectTable<SlotState> s_slots{"value_io", static_cast<std::size_t>(grenton::runtime::kVmSlotCap)};

// Allocation warning injected from src/ (nullptr in native tests) and its once-per-script-load flag.
void (*s_alloc_warn)(const char *msg) = nullptr;
bool s_alloc_warned = false;

// AnalogOUT value callback injected from src/.
void (*s_analog_out_cb)(std::uint32_t sn, std::uint8_t number, double volts) = nullptr;

// Reset hook: a new script puts other objects under the same slot numbers, so every state is freed.
void reset_slots()
{
  s_slots.clear();
  s_alloc_warned = false;
}

} // namespace

// Slot state or nullptr (out of range, no value object created there).
SlotState *slot_state(int slot)
{
  if (slot < 0 || slot >= grenton::runtime::kVmSlotCap)
  {
    return nullptr;
  }
  return s_slots.find(slot);
}

// Count of the slot table.
std::size_t slot_count()
{
  return s_slots.count();
}

// Table entry `i` with its key as the slot.
SlotState *slot_entry(std::size_t i, int &slot)
{
  slot = s_slots.key_at(i);
  return s_slots.at(i);
}

// State of the calling object (argument 1) when it holds `kind`.
SlotState *self_state(lua_State *state, Kind kind, int &slot)
{
  slot = grenton::runtime::self_slot(state);
  SlotState *s = slot_state(slot);
  return s != nullptr && s->kind == kind ? s : nullptr;
}

// Module SN from the module object (argument 3) and number (argument 4), like io_din8's construct_io;
// the fields start with the CLU start values.  Without memory for the state the object keeps its feature
// cells only (the allocation failure is reported once per script load).
void construct_value(lua_State *state, int slot, Kind kind)
{
  std::uint32_t sn = 0;
  if (grenton::runtime::module_object_sn(state, 3, sn))
  {
    const std::uint8_t number = lua_isnumber(state, 4) ? static_cast<std::uint8_t>(lua_tointeger(state, 4)) : 0u;
    grenton::runtime::set_slot_address(state, slot, sn);
    grenton::runtime::set_slot_number(state, slot, number);
  }
  SlotState *s = (slot >= 0 && slot < grenton::runtime::kVmSlotCap) ? s_slots.find_or_create(slot) : nullptr;
  if (s != nullptr)
  {
    *s = SlotState{};
    s->kind = kind;
  }
  else if (!s_alloc_warned)
  {
    // The flag is kept also without a warning hook: alloc_failed() reports it to the dashboard.
    s_alloc_warned = true;
    if (s_alloc_warn != nullptr)
    {
      s_alloc_warn("value_io: slot state alloc failed; analog and 1-Wire objects keep start values");
    }
  }
}

// Raises the planned events; a step with an argument goes as {1 = number} (EVENT_ARGS_FLOAT).
void raise_plan(lua_State *state, int slot, const grenton::value_events::Plan &plan)
{
  LuaFeatureHost host{state};
  module_logic::raise_plan(host, slot, plan);
}

// Calls the injected AnalogOUT callback.
void notify_analog_out(std::uint32_t sn, std::uint8_t number, double volts)
{
  if (s_analog_out_cb != nullptr && sn != 0)
  {
    s_analog_out_cb(sn, number, volts);
  }
}

} // namespace detail

// The once-per-load allocation warning flag doubles as the dashboard flag.
bool alloc_failed()
{
  return detail::s_alloc_warned;
}

// Picks the class 12 table from the hardware type of the module object (argument 3).
const grenton::runtime::ClassPlugin *class12_variant(lua_State *state)
{
  std::uint8_t hw = 0;
  if (!grenton::runtime::module_object_hw(state, 3, hw))
  {
    return nullptr;
  }
  if (hw == detail::kHwAnalogDin)
  {
    return &detail::analog_in_plugin();
  }
  if (hw == detail::kHwIoModuleDin8)
  {
    return &detail::io8_voltage_plugin();
  }
  if (hw == detail::kHwDigitalInputMini)
  {
    return &detail::mini_voltage_plugin();
  }
  return nullptr;
}

// Injects the allocation warning.
void set_alloc_warn(void (*warn)(const char *msg))
{
  detail::s_alloc_warn = warn;
}

// Injects the AnalogOUT value callback.
void set_analog_out_cb(void (*cb)(std::uint32_t sn, std::uint8_t number, double volts))
{
  detail::s_analog_out_cb = cb;
}

// Registers AnalogOUT (13), ONEW_SENSOR (23), the class 12 variant, the AnalogOUT tick and the reset hook.  A failed
// allocation at OBJECT:new is not fatal: the object then keeps its start values (warned once per load).
bool register_plugin()
{
  return grenton::runtime::register_class(detail::analog_out_plugin()) &&
         grenton::runtime::register_class(detail::one_wire_plugin()) &&
         grenton::runtime::register_variant(12, &class12_variant) &&
         grenton::runtime::register_tick(&detail::tick_analog_out) &&
         grenton::runtime::register_reset(&detail::reset_slots);
}

} // namespace modules_objects::value_io
