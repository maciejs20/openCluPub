#pragma once

// Value objects of the module catalogue (docs/grenton.md 8.4): AnalogIN (class 12) and AnalogOUT
// (class 13) of ANALOG_DIN, ONEW_SENSOR (class 23) of a 1-Wire sensor, and the PowerSupplyVoltage of
// IO_MODULE_DIN_8 and DIGITAL_INPUT_MINI_FM (an AnalogIN item of the CLU, lAnalogINClass, reported by the module
// in its STATUS like an analog input; fixed 24.0 V, A-4).  The field logic and the events come from
// lib/modules/value_events (CLU lAnalogINClass, lAnalogOUTClass, l1WireClass); this plugin binds them to the Lua
// objects.
//
// Class 12 is one Lua class in the CLU (lAnalogINClass for every module, dump:269960-269963), but OM
// gives it a different table per module: io_din8 registers class 12 (PowerSupplyVoltage of
// other modules) and this plugin registers the class 12 variant class12_variant(), which picks
// AnalogIN for ANALOG_DIN (hwType 0x19) and the AnalogIN voltage objects of IO_MODULE_DIN_8 (0x1e) and
// DIGITAL_INPUT_MINI_FM (0x37), each with its OM table plus the hidden lAnalogINClass features (2 Scale,
// 4 RawValue, 7 StatisticState, 8 Load).
// The DIN objects of DIGITAL_INPUT_MINI_FM are class 3 of io_din8 (same table, same lDinClass,
// lib/modules/button_timing with kDinParams).
//
// The values come from the data sources (the MQTT plugin and the 1-Wire bus plugin, through the grenton
// task): apply_*() are their entry points.  Until a source reports, an AnalogIN reads 0 and an ONEW_SENSOR
// -255 with Status 0, the start values of the CLU (value_events.h).  A 1-Wire reading passes the model of the
// sensor's hub module first (value_events hub_report.h, N-3/N-4).
//
// All functions must be called from the grenton task only (or a native test).

#include <cstddef>
#include <cstdint>

#include "hub_report.h"
#include "one_wire.h"

struct lua_State;

namespace grenton::runtime
{
struct ClassPlugin;
}

namespace modules_objects::value_io
{

// Registers classes 13 and 23, the class 12 variant and the reset hook.  The state of each object is
// allocated by its OBJECT:new (object_table allocator) and freed on reload.  Must be called once before
// OBJECT:new.
// false = catalogue full or a class taken.
bool register_plugin();

// Class 12 variant (runtime::register_variant): AnalogIN on a module object with
// hwType 0x19, the PowerSupplyVoltage AnalogIN on 0x1e and 0x37, nullptr (keep io_din8's
// class 12) otherwise.  Argument 3 of OBJECT:new must be the module object.
const grenton::runtime::ClassPlugin *class12_variant(lua_State *state);

// Injects the warning for an allocation failure (once per script load); before register_plugin().
void set_alloc_warn(void (*warn)(const char *msg));
// True when a value object of the current script load got no slot state (the warning above was given); false
// again at the next load.  Read by the grenton task.
bool alloc_failed();

// Injects the AnalogOUT value callback: cb(module SN, AnalogOUT number, volts) after every change of
// the output value (the value channel of the port, docs/clu-plugins.md).  nullptr unregisters.
void set_analog_out_cb(void (*cb)(std::uint32_t sn, std::uint8_t number, double volts));

// Module report of AnalogIN `number` of module `sn`: voltage in 1/100 V (lAnalogINClass_Isr).
// Unknown object: nothing.
void apply_analog_input(lua_State *state, std::uint32_t sn, std::uint8_t number, std::uint32_t hundredths);

// Module report `hundredths` for every PowerSupplyVoltage of IO_MODULE_DIN_8 and DIGITAL_INPUT_MINI_FM of the
// current script (the grenton task calls it once after every load with 2400, A-4: the module's first STATUS
// after the CLU start, postponed until Lua runs).
void report_supply_voltages(lua_State *state, std::uint32_t hundredths);

// Module report `hundredths` for the PowerSupplyVoltage objects of module `sn` only (the voltage record of one
// module's STATUS, e.g. after FORCE_GET_STATUS or a module reset from port 24).
void report_supply_voltage(lua_State *state, std::uint32_t sn, std::uint32_t hundredths);

// RESET (0x07) of the ANALOG_DIN module `sn` (port 24 `reset_tfbus`): every AnalogOUT output of it drops to 0 V with
// ramp 0 and stays there until the CLU value changes (value_events::analog_out_module_reset); a changed output goes to
// the AnalogOUT callback.  The objects' Value and features are not touched (they are the CLU's).
void reset_module(lua_State *state, std::uint32_t sn);

// Moves the simulated ANALOG_DIN outputs (module ramp, value_events::analog_out_follow) up to `now_ms` and
// reports a changed output to the AnalogOUT callback.  Returns true while an output still ramps (the grenton task
// then comes back within cfg::kAoutRampPassMs, I-15).  Grenton task, every loop pass.
bool poll_analog_outputs(lua_State *state, std::uint32_t now_ms);

// One report of a 1-Wire data source (the bus plugin or an MQTT channel) for the sensor object (module_logic).
using OneWireReport = module_logic::one_wire::Report;

// Applies `r` to the ONEW_SENSOR object with SN `sn`: the identity first, then the records the hub module makes
// from the loss or the reading (hub_report.h) – a value record as the reading (vectors 1/2, which also connects a
// disconnected sensor) before a state record (vector 9: 0 read failed, 1 valid, 2 power-on value 85.0).
void apply_one_wire_report(lua_State *state, std::uint32_t sn, const OneWireReport &r);

} // namespace modules_objects::value_io
