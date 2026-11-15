// Class 2 plugin: the module object of om.lua, `mm_<SN> = OBJECT:new(2, 0x<SN>, 0x<hwType>, "<snhex>")`
// (docs/grenton.md F-36), made like the CLU's lModuleClass (F-91, D-28).  The CLU takes a slot of the module
// pool of the hardware type without asking the bus (TFBus_CreateModule, dump:355062), so every module object
// exists (the pool limit is checked by OBJECT:new in the runtime); its only feature, 0 Connected, is
// TFBus_Alive - true once the module answered on the bus.  On the panel the modules on its module list are the
// ones that answer, so Connected is true for them and false for any other; such a module is counted for the
// dashboard.  The slot also keeps the SN and hardware type, so the elements created from it (DIN, DOUT,
// AnalogIN, ONEW_SENSOR) read the SN (io_din8) and the class 12 variant tells the module type (analog).
//
// All functions in this file run on the grenton task.

#include <climits>

#include "lua.hpp"

#include "module_obj/module_obj.h"

#include "class_catalog.h"
#include "feature_tables.h"
#include "clu_number.h"

#include <cstdint>

namespace clu_objects::module_obj
{
namespace
{

// Feature table of lModuleClass: module_logic feature_tables.h (shared with the static engine); push() gives the
// Connected cell to Lua as a boolean.
constexpr const grenton::gen::XmlFeature (&kFeatures)[1] = module_logic::tables::kModuleFeatures;
constexpr int kConnected = module_logic::tables::kModuleConnected;

// Hardware type argument (argument 4) as the 64-bit integer the CLU compares; 0 when it is not a number.
std::uint64_t hw_type_arg(lua_State *state)
{
  return lua_isnumber(state, 4) ? grenton::runtime::clu_d2ulz(lua_tonumber(state, 4)) : 0;
}

// construct callback: stores the SN (argument 3) as the slot address and the low byte of the hardware type
// (argument 4) as the slot number (read back by module_object_hw()), then sets Connected from the panel's
// module list; a module not on the list is counted for the dashboard.  Runs before elements are built.
void construct(lua_State *state, int slot)
{
  if (!lua_isnumber(state, 3))
  {
    grenton::runtime::note_missing_module(state);
    return;
  }
  const auto sn = grenton::runtime::clu_d2uiz(lua_tonumber(state, 3));
  grenton::runtime::set_slot_address(state, slot, sn);
  const auto hw = static_cast<std::uint32_t>(hw_type_arg(state));
  if (lua_isnumber(state, 4))
  {
    grenton::runtime::set_slot_number(state, slot, static_cast<std::uint8_t>(hw & 0xffu));
  }
  const bool on_list = grenton::runtime::ask_module(state, sn, hw);
  grenton::runtime::write_int_feature(state, slot, kConnected, on_list ? 1 : 0);
  if (!on_list)
  {
    grenton::runtime::note_missing_module(state);
  }
}

// push callback of get(index): Connected as a boolean.  Other indexes are left to the host (nil).
bool push(lua_State *state, int index)
{
  if (index != kConnected)
  {
    return false;
  }
  std::int64_t value = 0;
  const int slot = grenton::runtime::self_slot(state);
  if (!grenton::runtime::read_int_feature(state, slot, kConnected, value))
  {
    return false;
  }
  lua_pushboolean(state, value != 0 ? 1 : 0);
  return true;
}

// accept callback: every module object is a real object of the CLU (F-91), never a stub.
bool accept(lua_State *)
{
  return true;
}

} // namespace

// Registers class 2 in the class catalogue. Called once from clu_registry::register_all().
bool register_plugin()
{
  const grenton::runtime::ClassPlugin plugin{
      .class_id = grenton::runtime::kModuleClass,
      .name = "Module",
      .features = kFeatures,
      .feature_count = sizeof kFeatures / sizeof kFeatures[0],
      .push = &push,
      .construct = &construct,
      .accept = &accept,
  };
  return grenton::runtime::register_class(plugin);
}

} // namespace clu_objects::module_obj
