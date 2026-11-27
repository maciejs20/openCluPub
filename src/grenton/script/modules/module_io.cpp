// Module objects of the Lua engine (src/grenton/script/modules/, built with Lua outside a gatealarm image:
// scripts/build/features.py "clu_classes"): the allocators and callbacks of lib/modules/modules_objects (io_din8,
// value_io), the port inputs and values to their Lua objects and the module-side output timing.
// prepare_module_objects() runs on the app task before the grenton task exists; the rest on the grenton task.

#include "grenton/script/script.h"

#include <Arduino.h>

#include <cstdint>

#include "io_din8/io_din8.h"
#include "value_io/value_io.h"

#include "bsp/board.h"
#include "core/log.h"
#include "core/psram.h"
#include "grenton/script/smartpanel/panel_hooks.h"
#include "task_loop.h"

namespace grenton::internal
{

namespace
{
constexpr const char *kTag = "clu";

// Drains the port-input queue and delivers events to the Lua DIN objects (TF-Bus gate and lDinClass_Isr in
// io_din8; the module filter of a pin ran in the ESP32 plugin, MQTT inputs have none, A-41); the state given to the
// object goes to the port snapshot for the MQTT mirror.
void step_drain_port_input()
{
  const ScriptState &s = script();
  grenton::PortInputEvent ev;
  while (grenton::take_port_input(ev))
  {
    if (task_loop::should_deliver_port_input(s.lua != nullptr, s.lua ? s.lua->opened() : false))
    {
      modules_objects::io_din8::apply_din_input(s.lua->state(), ev.sn, ev.port_index, ev.value, ev.edge_count);
      grenton::internal::update_din_state(ev.sn, ev.port_index, ev.value);
    }
  }
}

// True while an ANALOG_DIN output ramps: the loop sleeps at most cfg::kAoutRampPassMs (I-15).  Grenton task only.
bool s_aout_ramping = false;

// Module-side timing of the outputs with ms resolution: the DOUT Switch/SwitchOff deadlines (Z-501) and the
// ANALOG_DIN output ramps (Z-503).  Every loop pass while the VM is open.
void step_module_outputs()
{
  const ScriptState &s = script();
  if (s.lua == nullptr || !s.lua->opened())
  {
    return;
  }
  const auto now = static_cast<std::uint32_t>(millis());
  modules_objects::io_din8::poll_outputs(s.lua->state(), now);
  s_aout_ramping = modules_objects::value_io::poll_analog_outputs(s.lua->state(), now);
}

// Applies one value report to its Lua object; the SmartPanel sensors go through the SmartPanel hooks.
void apply_value_report(lua_State *state, std::uint32_t sn, const devices::ValueReport &r)
{
  switch (r.sink)
  {
  case devices::ValueSink::AnalogIn:
    modules_objects::value_io::apply_analog_input(state, sn, r.number, static_cast<std::uint32_t>(r.scaled));
    break;
  case devices::ValueSink::OneWire:
    // 1-Wire readings go through apply_one_wire_report (hub model) in step_drain_port_value.
    break;
  case devices::ValueSink::PanelTemp:
  case devices::ValueSink::PanelLight:
    if constexpr (board::kFeatures.smartpanel)
    {
      panel_hooks::apply_sensor(state, r.sink == devices::ValueSink::PanelTemp, r.value);
    }
    break;
  case devices::ValueSink::None:
    break;
  }
}

// Drains the value-input queue: every event updates the port's data state (a pause report only its
// paused flag); a value reaches Lua only while the scripts are loaded (like the DIN inputs).  The reports
// of a 1-Wire sensor go to its object together: the identity, then the records the model of its hub module makes
// from the loss or the reading (value_io::apply_one_wire_report); other values through apply_value_report().
void step_drain_port_value()
{
  const ScriptState &s = script();
  grenton::PortValueEvent ev;
  while (grenton::take_port_value(ev))
  {
    const bool deliver =
        task_loop::should_deliver_port_input(s.lua != nullptr, s.lua ? s.lua->opened() : false);
    devices::ValueReport report;
    const bool has_report = take_value_report(ev, report);
    if (!deliver || ev.pause_report)
    {
      continue;
    }
    // Only the sensor sources set these flags; a reading of a sensor port has the OneWire sink.
    const bool one_wire = ev.has_ident || ev.lost ||
                          (has_report && report.sink == devices::ValueSink::OneWire);
    if (!one_wire)
    {
      if (has_report)
      {
        apply_value_report(s.lua->state(), ev.sn, report);
      }
      continue;
    }
    modules_objects::value_io::OneWireReport r;
    r.has_ident = ev.has_ident;
    r.hub_sn = ev.hub_sn;
    r.sensor_sn = ev.sensor_sn;
    r.lost = ev.lost && !ev.has_value;
    r.has_value = has_report && report.sink == devices::ValueSink::OneWire;
    r.hundredths = report.scaled;
    // A sensor whose hub is not known follows the DIGITAL_IN_FM rules (the hub of every sensor is validated on
    // the list; None only on a lock timeout).
    r.hub_kind = sensor_hub_type(ev.sn) == devices::HubType::AnalogDin ? grenton::value_events::HubKind::AnalogDin
                                                                       : grenton::value_events::HubKind::DigitalInFm;
    modules_objects::value_io::apply_one_wire_report(s.lua->state(), ev.sn, r);
  }
}

} // namespace

// The io_din8 allocator, slot count and warning, and the value_io warning.
void prepare_module_objects()
{
  // Inject the PSRAM allocator hooks before register_plugin() so arrays land in PSRAM (Z-117, Z-121).
  modules_objects::io_din8::set_io_allocator(psram::allocate);
  // The per-slot DOUT/DIN arrays hold the board's object slots (kVmSlotCap stays the CLU upper bound).
  modules_objects::io_din8::set_io_slot_count(static_cast<int>(board::kLimits.object_slots));
  // Inject the one-shot warning log for DOUT/DIN allocation failures (Z-117, Z-121).
  modules_objects::io_din8::set_io_alloc_warn(
      [](const char *msg) { LOGW(kTag, "%s", msg); });
  // Warning when an analog or 1-Wire object gets no state block (once per script load).
  modules_objects::value_io::set_alloc_warn(
      [](const char *msg) { LOGW(kTag, "%s", msg); });
}

// The DOUT, Inertion and AnalogOUT callbacks into the port snapshot.
void install_module_hooks()
{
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

// Port inputs to the DIN objects, output timing, value inputs to the value objects.
void step_module_io()
{
  step_drain_port_input();
  step_module_outputs();
  step_drain_port_value();
}

// The next DOUT deadline of io_din8.
std::uint32_t module_outputs_left_ms(lua_State *state, std::uint32_t now)
{
  return modules_objects::io_din8::outputs_left_ms(state, now);
}

// The ramp flag of the last output pass.
bool module_aout_ramping()
{
  return s_aout_ramping;
}

// io_din8 or value_io state allocation failed.
bool module_objects_alloc_failed()
{
  return modules_objects::io_din8::io_alloc_failed() || modules_objects::value_io::alloc_failed();
}

} // namespace grenton::internal
