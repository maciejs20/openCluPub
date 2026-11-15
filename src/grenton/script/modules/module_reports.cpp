// Value reports of the Lua engine to the module objects after a script load (src/grenton/script/, built only with
// Lua): the fixed supply voltages (A-4, N-8) and the held source values of the SmartPanel sensors and AnalogIN (SP-1),
// read from the port-outputs snapshot through the module's copies (modules/catalog.cpp) and applied to the Lua
// objects outside its lock.  Grenton task only.

#include "grenton/script/script.h"

#include "value_io/value_io.h"

#include "bsp/board.h"
#include "grenton/script/smartpanel/panel_hooks.h"
#include "module_voltage.h"

namespace grenton::internal
{

// The module voltage of every type (A-4) in hundredths: the PowerSupplyVoltage AnalogIN objects, then AnalogIN7 of
// the ANALOG_DIN modules without a source on that input (the SN list is copied under the mutex, Lua runs after).
void report_fixed_supply(lua_State *state)
{
  const auto hundredths = static_cast<std::uint32_t>(grenton::proto::kModuleSupplyVoltage * 100.0 + 0.5);
  modules_objects::value_io::report_supply_voltages(state, hundredths);
  // ANALOG_DIN is a TF-Bus module: at most kMaxBusModules of them.
  std::uint32_t sns[devices::kMaxBusModules] = {};
  const std::size_t count = copy_unbound_supply_inputs(sns, devices::kMaxBusModules, "report_fixed_supply");
  for (std::size_t i = 0; i < count; ++i)
  {
    modules_objects::value_io::apply_analog_input(state, sns[i], devices::kAnalogDinSupplyInput, hundredths);
  }
}

// The SmartPanel sensor seeds from the held PanelTemp / PanelLight values (filler without one).
void seed_panel_sensors()
{
  psram::Array<devices::HeldValueReport> held;
  const std::size_t count = copy_held_reports(held, "seed_panel_sensors");
  bool has_temp = false;
  bool has_light = false;
  double temp = 0;
  double light = 0;
  for (std::size_t i = 0; i < count; ++i)
  {
    const devices::ValueReport &r = held[i].report;
    if (r.sink == devices::ValueSink::PanelTemp)
    {
      has_temp = true;
      temp = r.value;
    }
    else if (r.sink == devices::ValueSink::PanelLight)
    {
      has_light = true;
      light = r.value;
    }
  }
  if constexpr (board::kFeatures.smartpanel)
  {
    panel_hooks::seed_sensors(has_temp, temp, has_light, light);
  }
}

// Every held AnalogIn value applied again, outside the port-outputs lock.
void report_held_values(lua_State *state)
{
  psram::Array<devices::HeldValueReport> held;
  const std::size_t count = copy_held_reports(held, "report_held_values");
  for (std::size_t i = 0; i < count; ++i)
  {
    const devices::ValueReport &r = held[i].report;
    if (r.sink == devices::ValueSink::AnalogIn)
    {
      modules_objects::value_io::apply_analog_input(state, held[i].sn, r.number, static_cast<std::uint32_t>(r.scaled));
    }
  }
}

} // namespace grenton::internal
