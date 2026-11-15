// TF-Bus requests of the port 24 shell to the emulated modules (operator 2026-10-16): FORCE_GET_STATUS of `force_ask`
// and RESET of `reset_tfbus`.  The module of a serial number does what its firmware does with the request
// (grenton_devices force_status_effect / reset_effect), applied to the Lua objects of the running script through
// lib/modules/modules_objects.  Grenton task only (Lua and the module list belong to it).

#include "grenton/script/script.h"

#include <cstdint>

#include "core/log.h"
#include "io_din8/io_din8.h"
#include "module_voltage.h"
#include "value_io/value_io.h"

namespace grenton::internal
{
namespace
{

constexpr const char *kTag = "clu";

// Catalogue type of the module `sn` of the panel's list, or nullptr when it is not on the list.
const char *module_type(std::uint32_t sn)
{
  const Runtime &rt = runtime();
  if (rt.work == nullptr || sn == 0)
  {
    return nullptr;
  }
  const devices::List &list = rt.work->devices;
  for (std::uint8_t i = 0; i < list.count; ++i)
  {
    if (list.modules[i].sn == sn)
    {
      return list.modules[i].type;
    }
  }
  return nullptr;
}

// The Lua state of the running script, or nullptr while no script runs (the module objects do not exist then).
lua_State *script_state()
{
  runtime::Vm *vm = script().lua;
  return vm != nullptr && vm->opened() ? vm->state() : nullptr;
}

// The fixed module voltage (A-4) in hundredths, as report_fixed_supply sends it.
std::uint32_t supply_hundredths()
{
  return static_cast<std::uint32_t>(grenton::proto::kModuleSupplyVoltage * 100.0 + 0.5);
}

// Applies `effect` of module `sn` to the objects of the script.
void apply_effect(std::uint32_t sn, const devices::BusRequestEffect &effect)
{
  lua_State *state = script_state();
  if (state == nullptr)
  {
    return;
  }
  if (effect.io8_reset)
  {
    modules_objects::io_din8::reset_module(state, sn);
  }
  if (effect.analog_out_reset)
  {
    modules_objects::value_io::reset_module(state, sn);
  }
  if (effect.supply_report)
  {
    modules_objects::value_io::report_supply_voltage(state, sn, supply_hundredths());
  }
}

} // namespace

// FORCE_GET_STATUS to module `sn` (port 24 `force_ask`).
void module_force_status(std::uint32_t sn)
{
  apply_effect(sn, devices::force_status_effect(module_type(sn)));
}

// RESET of module `sn` (port 24 `reset_tfbus`); logged, since it switches the outputs of the module off.
void module_reset(std::uint32_t sn)
{
  const char *type = module_type(sn);
  LOGI(kTag, "reset_tfbus: module %u (%s)", static_cast<unsigned>(sn), type != nullptr ? type : "?");
  apply_effect(sn, devices::reset_effect(type));
}

} // namespace grenton::internal
