#pragma once

// Field logic of the CLU value objects, taken from the original firmware (docs/clu-firmware, dump
// CLU_ZWAVE_2 5.13.02-2419): AnalogIN (class 12, lAnalogINClass), AnalogOUT (class 13,
// lAnalogOUTClass) of the ANALOG_DIN module and ONEW_SENSOR (class 23, l1WireClass) of a 1-Wire
// sensor.  Every function changes the fields of one object and returns the events the CLU raises
// for that change, in the CLU order; the caller (lib/modules/modules_objects value_io) raises them in Lua.
//
// Pure logic: no Lua, no hardware, no allocation; callable from any thread, not re-entrant per
// object (the caller owns the fields).  Invariants: the fields hold the CLU units (AnalogIN volts,
// AnalogOUT DAC steps of 1/400 V, ONEW_SENSOR tenths of a degree).

#include <cstddef>
#include <cstdint>

namespace grenton::value_events
{

// One planned event: its number on the object (the XML event index) and, when `has_arg`, the number
// passed to the handler as event_args[1] (EVENT_ARGS_FLOAT).
struct Step
{
  std::uint8_t event = 0;
  bool has_arg = false;
  double arg = 0;
};

constexpr std::size_t kMaxSteps = 8;

// Events of one change, in the order the CLU raises them.
struct Plan
{
  Step steps[kMaxSteps] = {};
  std::uint8_t count = 0;

  // Appends one event; ignored when the plan is full (never happens: no change raises 8 events).
  void add(std::uint8_t event, bool has_arg = false, double arg = 0)
  {
    if (count < kMaxSteps)
    {
      steps[count] = Step{event, has_arg, arg};
      ++count;
    }
  }
};

// ---- AnalogIN (lAnalogINClass, dump:297964-298665) ----

// Event numbers of AnalogIN (module_2_0_ANALOG_DIN_fv01_02.h; the same numbers in lAnalogINClass_Isr).
enum AnalogInEvent : std::uint8_t
{
  kAinOnValueChange = 0,
  kAinOnValueLower = 1,
  kAinOnValueRise = 2,
  kAinOnOutOfRange = 3,
  kAinOnSwitchOn = 4,
  kAinOnSwitchOff = 5,
  kAinOnInRange = 6,
};

// Fields of one AnalogIN with the start values of lAnalogINClass_Init (dump:298346-298397):
// curr 0, prev 0, scale 1, min 0, max 24, sensitivity 0.01 V.  `curr` is the measured voltage.
struct AnalogIn
{
  double curr = 0;
  double prev = 0;
  double scale = 1;
  double min = 0;
  double max = 24;
  double sensitivity = 0.01;
};

// A module report of the voltage in hundredths of a volt (lAnalogINClass_Isr vector 2, TF-Bus 2.0
// branch, dump:298435-298665).  The same value as `curr` changes nothing.  Otherwise `curr` takes it;
// only a change from `prev` larger than `sensitivity` raises OnValueChange (with the scaled value),
// OnValueRise or OnValueLower, the range events against min/scale and max/scale, and moves `prev`.
Plan analog_in_report(AnalogIn &fields, std::uint32_t hundredths);
// Feature Value (index 0): the scaled value curr * scale (lAnalogIN_myScaledValue).
double analog_in_value(const AnalogIn &fields);
// Feature Value% (index 1), TF-Bus 2.0: curr * 100 / (max / scale) (lAnalogINClass_ValuePr).
double analog_in_percent(const AnalogIn &fields);
// MinValue / MaxValue setters of TF-Bus 2.0: the new minimum is taken only below `max`, the new
// maximum only above `min` (lAnalogINClass_MinValue / _MaxValue); false = value ignored.
bool analog_in_set_min(AnalogIn &fields, double value);
bool analog_in_set_max(AnalogIn &fields, double value);

// ---- AnalogOUT (lAnalogOUTClass, dump:298743-299292, accept_new_value dump:299854-299984) ----

enum AnalogOutEvent : std::uint8_t
{
  kAoutOnValueChange = 0,
  kAoutOnValueLower = 1,
  kAoutOnValueRise = 2,
  kAoutOnOutOfRange = 3,
  kAoutOnSwitchOn = 4,
  kAoutOnSwitchOff = 5,
};

// DAC steps per volt of the CLU (`value = val * 400`, 4000 = 10 V).
constexpr double kAoutStepsPerVolt = 400.0;

// Fields of one AnalogOUT with the start values of lAnalogOUTClass_Init (dump:299238-299292):
// value 0, max 4000 (10 V), min 0, scale 1000 (1:1), ramp 500 ms (XML initValue; Init leaves it to OM).
struct AnalogOut
{
  std::uint32_t value = 0;
  std::uint32_t min = 0;
  std::uint32_t max = 4000;
  std::uint32_t scale = 1000;
  std::uint32_t ramp = 500;
  // Timer fields of lAnalogOUTClass_Init (dump:299238-299292, offsets 0x2c-0x40), all 0 at start:
  // HOLDVAL (HoldValue direction, 0 = up), HOLDTIME (ms until the hold ends), TIM_SW (ms until the
  // Switch* timeout), TIM_SW_VAL (value set when TIM_SW runs out), LAST_VALUE (value at the last hold
  // end, the "previous" value of its events; Init copies VALUE = 0).
  std::uint32_t hold_val = 0;
  std::uint32_t hold_time = 0;
  std::uint32_t tim_sw = 0;
  std::uint32_t tim_sw_val = 0;
  std::uint32_t last_value = 0;
  // Module side, simulated by openClu like ANALOG_DIN 1.2.13 (`aout_set_ramp` 0x3CDC, `aout_poll` 0x3CEC,
  // docs/module-firmware/reference/analog-din.md 3.2): the ramp the CLU last sent with TFB_REQ_SETDACRAMP
  // (`(uint16)(ramp / 10)` record, kept as that number * 10 ms; 0 after a module reset), the output in CLU units
  // (V * 400, no per-output DAC calibration, A-49), the time of its last ramp step and whether a ramp runs.
  std::uint32_t module_ramp = 0;
  std::uint32_t output = 0;
  std::uint32_t last_step_ms = 0;
  bool ramping = false;
  // The module took RESET (port 24 `reset_tfbus`): its DAC is 0 and it keeps 0 until the CLU sends another value
  // (`lost_value` is the CLU value at the reset; analog-din.md 4: outputs drop to 0 until the CLU sends values).
  bool module_lost = false;
  std::uint32_t lost_value = 0;
};

// Step of the CLU timer `on_timer` of AnalogOUT (LUATIMER_DELAY, `CMP R0, #100` at 0xa34ca); openClu
// calls analog_out_tick once per plugin tick of the same length (grenton::runtime::kLuaTimerStepMs).
constexpr std::uint32_t kAoutTimerStepMs = 100;
// HOLDTIME set by every HoldValue call (`MOV.W R0, #300` at 0xa31ae).
constexpr std::uint32_t kAoutHoldTimeMs = 300;

// Which of the three switch methods (lAnalogOUTClass_Switch, _SwitchOn, _SwitchOff).
enum class AoutSwitch : std::uint8_t
{
  Toggle,
  On,
  Off,
};

// Value setter (feature 0 / method SetValue, lAnalogOUTClass_Value): `volts * 400` cut to uint32
// (a negative number gives 0), OnOutOfRange and clamping outside min..max, then the events of
// accept_new_value (TF-Bus 2.0 branch).
Plan analog_out_set_value(AnalogOut &fields, double volts);
// Control function (lAnalogOUTClass_Control, us:6892, the output of a Thermostat bound to the AnalogOUT): as the
// Value setter, but `value * 400` is computed in float like the CLU (`(uint_32)(val * 400)` with a float val).
Plan analog_out_control(AnalogOut &fields, float value);
// ScaledValue setter (feature 1 / SetScaledValue): `value * 400 * 1000 / scale`, rounded; with scale 0
// the CLU returns nil and changes nothing (`changed` false).
Plan analog_out_set_scaled(AnalogOut &fields, double value, bool &changed);
// Feature Value in volts (value / 400) and ScaledValue (value * scale / 400000).
double analog_out_volts(const AnalogOut &fields);
double analog_out_scaled(const AnalogOut &fields);
// Scale setter (`scale * 1000` cut to uint32) and getter.
void analog_out_set_scale(AnalogOut &fields, double scale);
double analog_out_scale(const AnalogOut &fields);
// Min / Max setters (volts): min only in 0 <= v < max/400, max only in min/400 < v <= 10; false = ignored.
bool analog_out_set_min(AnalogOut &fields, double volts);
bool analog_out_set_max(AnalogOut &fields, double volts);
// Ramp setter (lAnalogOUTClass_Ramp): `(uint_32)` cut of the number in ms; the CLU also sends it to the
// module as SETDACRAMP (`module_ramp`).
void analog_out_set_ramp(AnalogOut &fields, double ramp);
// HoldValue (method 6, lAnalogOUTClass_Hold dump:299295-299410): one step of 400000 / ramp DAC steps up
// (HOLDVAL 0) or down (HOLDVAL 1), clamped to max / min, and HOLDTIME 300 ms.  `ramp` is the argument
// when `has_ramp` (a Lua number), else the Ramp field; 0 counts as 10.  No events here: they come from
// analog_out_tick when the hold ends.
void analog_out_hold(AnalogOut &fields, bool has_ramp, std::uint32_t ramp);
// Switch / SwitchOn / SwitchOff (methods 7-9, dump:299411-299675): Value to max or min (Switch: max
// when value <= min, else min), TIM_SW_VAL to the other end, TIM_SW = `timeout` ms when > 0 (0 keeps a
// running timer), the module ramp from the argument or the Ramp field; returns the accept_new_value events.
Plan analog_out_switch(AnalogOut &fields, AoutSwitch kind, double timeout, bool has_ramp, double ramp);
// One step of the CLU `on_timer` (dump:299676-299783): TIM_SW countdown with the switch back to
// TIM_SW_VAL, then HOLDTIME countdown with the hold end (HOLDVAL flips, events against LAST_VALUE).
Plan analog_out_tick(AnalogOut &fields);
// Module ramp step period in ms for the ramp R (ms): P = max(1, R / 100) (aout_set_ramp).
std::uint32_t analog_out_step_period(std::uint32_t module_ramp);
// Module ramp step in output units: S = P * 4095 / R (aout_set_ramp).
std::uint32_t analog_out_step_size(std::uint32_t module_ramp);
// Moves the simulated module output towards `value` up to the time `now_ms` (aout_poll): with module ramp 0 at
// once; otherwise a step of S whenever more than P ms passed since the last step (every P + 1 ms), the first
// step at once when a ramp starts, a snap to the target when it is at most S away.  A new value during a ramp
// continues from the current output.  Steps openClu's pass came late for are made up, so the output follows
// the module's timetable.  true = output changed.
bool analog_out_follow(AnalogOut &fields, std::uint32_t now_ms);
// The module side of a RESET (0x07) of ANALOG_DIN 1.2.13: output (DAC) 0, module ramp 0, no ramp running; the output
// stays 0 (analog_out_follow does nothing) until the CLU value differs from the one at the reset.  true = the output
// changed.
bool analog_out_module_reset(AnalogOut &fields);
// Simulated module output in volts (output / 400).
double analog_out_output_volts(const AnalogOut &fields);

// ---- ONEW_SENSOR (l1WireClass, dump:312505-313106) ----

enum OneWireEvent : std::uint8_t
{
  kOwOnValueChange = 0,
  kOwOnValueRise = 1,
  kOwOnValueLower = 2,
  kOwOnOutOfRange = 3,
  kOwOnConnect = 4,
  kOwOnDisconnect = 5,
};

// UNREACHABLE_STATE of l1WireClass_Init: -2550 (-255.0 degrees), dump 0xa915c-0xa9162.  It is a
// valid temperature for one_wire_is_temperatur_valid, so Value reads -255 before the first reading.
constexpr std::int16_t kOwNoReading = -2550;
// Status values (l1WireClass_Init sets DISCONNECTED 0, l1WireClass_Isr compares with CONNECTED 1).
constexpr std::int16_t kOwDisconnected = 0;
constexpr std::int16_t kOwConnected = 1;

// Fields of one sensor with the start values of l1WireClass_Init (dump:312834-312875): value and prev
// -2550, threshold 10 (1.0 degree), min 0, max 1000 (100.0 degrees), status DISCONNECTED; the
// identity (hub and sensor serial numbers) is zero until the bus reports it (vector 7).
struct OneWire
{
  std::int16_t value = kOwNoReading;
  std::int16_t min = 0;
  std::int16_t max = 1000;
  std::int16_t trigger = 10;
  std::int16_t prev = kOwNoReading;
  std::int16_t status = kOwDisconnected;
  std::uint32_t hub_sn = 0;
  std::uint64_t sensor_sn = 0; // 48-bit sensor serial, reported unsigned (Z-1004)
};

// one_wire_is_temperatur_valid (dump:374510-374535): 850 (85.0, the DS18B20 power-on value) and
// 0x7fff are not temperatures; everything else is.
bool one_wire_valid(std::int16_t tenths);
// A reading in tenths of a degree (l1WireClass_Isr vectors 1 and 2).  An invalid reading or the
// current value changes nothing.  OnOutOfRange when outside min..max; OnValueChange (value / 10) with
// OnValueRise / OnValueLower when it moved at least `trigger` from `prev`; OnConnect on the first
// reading after a disconnect.
Plan one_wire_reading(OneWire &fields, std::int16_t tenths);
// Status report (vector 9): `raw` is the 16-bit parameter; its low byte is the new status.  The CLU
// compares the whole 16-bit value with CONNECTED for OnConnect (dump 0xa9300).
Plan one_wire_status(OneWire &fields, std::uint16_t raw);
// Feature Value: false = no temperature (the getter pushes nil); otherwise `out` = value / 10.
bool one_wire_value(const OneWire &fields, double &out);
// Setters of Threshold, MinValue and MaxValue: `value * 10` cut to int16 (l1WireClass_Threshold etc.).
void one_wire_set_threshold(OneWire &fields, double value);
void one_wire_set_min(OneWire &fields, double value);
void one_wire_set_max(OneWire &fields, double value);

} // namespace grenton::value_events
