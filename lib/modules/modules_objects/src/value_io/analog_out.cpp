// AnalogOUT objects (class 13 on ANALOG_DIN, lAnalogOUTClass of the CLU): features read from the slot
// fields (lib/modules/value_events), setters with events, the CLU method table (setters, HoldValue, Switch,
// SwitchOn, SwitchOff), the per-object timer `on_timer` run on the plugin tick, the module output ramp of
// ANALOG_DIN 1.2.13 run on the grenton pass with ms time (poll_analog_outputs), and the value callback that feeds
// the port's value channel with the simulated module output.  The feature table is the OM XML table plus the
// hidden lAnalogOUTClass_Properties indexes 6 StatisticState and 7 Load (dump 0x1f9a4-0x1f9c4, stored cells,
// A-6).  grenton task only.

// <climits> before lua.hpp: luaconf.h needs LLONG_MAX to pick the 64-bit lua_Integer.
#include <climits>

#include "lua.hpp"

#include "value_io/internal.h"
#include "value_io/value_io.h"

#include "lua_host/lua_feature_host.h"

#include "class_catalog.h"
#include "xml_tables.h"
#include "convert.h"

namespace modules_objects::value_io::detail
{
namespace
{

namespace ve = grenton::value_events;

// Feature indexes of AnalogOUT (module_2_0_ANALOG_DIN_fv01_02.h, lAnalogOUTClass_Properties
// dump:31020-31026).
constexpr int kValue = 0;
constexpr int kScaledValue = 1;
constexpr int kScale = 2;
constexpr int kRamp = 3;
constexpr int kMinValue = 4;
constexpr int kMaxValue = 5;
// Methods 0-5 of lAnalogOUTClass_Methods (dump:31008-31013) are the setters of features 0-5; 6-9 are
// lAnalogOUTClass_Hold, _Switch, _SwitchOn, _SwitchOff (dump:31014-31017, HoldValue, Switch, SwitchOn,
// SwitchOff in module_2_0_ANALOG_DIN_fv01_02.h).
constexpr int kLastSetter = 5;
constexpr int kHoldValue = 6;
constexpr int kSwitch = 7;
constexpr int kSwitchOn = 8;
constexpr int kSwitchOff = 9;

// AnalogOUT: XML kFw0Obj0Features + 6 StatisticState, 7 Load.
constexpr grenton::gen::XmlFeature kAoutFeatures[] = {
    {0, "Value", "num", "V", "0-10", true, true},
    {1, "ScaledValue", "num", "-", "0-100000", true, false},
    {2, "Scale", "num", "-", "0-10000", true, true},
    {3, "Ramp", "num", "ms", "0-15000", true, true},
    {4, "MinValue", "num", "V", "0-10", true, true},
    {5, "MaxValue", "num", "V", "0-10", true, true},
    {6, "StatisticState", "num", "number", nullptr, true, true},
    {7, "Load", "num", "W", nullptr, true, true},
};
static_assert(grenton::gen::module_2_0_ANALOG_DIN_fv01_02::kFw0Obj0FeaturesCount == 6,
              "AnalogOUT XML table changed: update kAoutFeatures");

// Moves the simulated module output up to `now_ms` (module ramp, ms time) and reports it to the value channel
// when it changed.
void follow_output(lua_State *state, int slot, SlotState &s, std::uint32_t now_ms)
{
  if (ve::analog_out_follow(s.aout, now_ms))
  {
    notify_analog_out(grenton::runtime::slot_address(state, slot), grenton::runtime::slot_number(state, slot),
                      ve::analog_out_output_volts(s.aout));
  }
}

// Raises the events of a value change and lets the output follow the new value at once (the first ramp step or
// the jump comes now).
void after_value(lua_State *state, int slot, SlotState &s, const ve::Plan &plan)
{
  raise_plan(state, slot, plan);
  follow_output(state, slot, s, grenton::runtime::host_now(state));
}

// Applies the setter of feature `index` with the number at stack position `arg`; false = not a field.
bool set_field(lua_State *state, int slot, SlotState &s, int index, int arg)
{
  bool changed = false;
  switch (index)
  {
  case kValue:
    after_value(state, slot, s, ve::analog_out_set_value(s.aout, luaL_checknumber(state, arg)));
    return true;
  case kScaledValue:
  {
    const ve::Plan plan = ve::analog_out_set_scaled(s.aout, luaL_checknumber(state, arg), changed);
    after_value(state, slot, s, plan);
    return true;
  }
  case kScale:
    ve::analog_out_set_scale(s.aout, luaL_checknumber(state, arg));
    return true;
  case kRamp:
    // The module gets ramp / 10 over TF-Bus; a running output ramp keeps going at the new rate.
    ve::analog_out_set_ramp(s.aout, luaL_checknumber(state, arg));
    return true;
  case kMinValue:
    ve::analog_out_set_min(s.aout, luaL_checknumber(state, arg));
    return true;
  case kMaxValue:
    ve::analog_out_set_max(s.aout, luaL_checknumber(state, arg));
    return true;
  default:
    return false;
  }
}

// push callback: the computed features (Ramp as an integer like lua_pushinteger in the CLU).
bool push_aout(lua_State *state, int index)
{
  int slot = -1;
  const SlotState *s = self_state(state, Kind::AnalogOut, slot);
  if (s == nullptr)
  {
    return false;
  }
  switch (index)
  {
  case kValue: lua_pushnumber(state, ve::analog_out_volts(s->aout)); return true;
  case kScaledValue: lua_pushnumber(state, ve::analog_out_scaled(s->aout)); return true;
  case kScale: lua_pushnumber(state, ve::analog_out_scale(s->aout)); return true;
  case kRamp: lua_pushinteger(state, static_cast<lua_Integer>(s->aout.ramp)); return true;
  case kMinValue: lua_pushnumber(state, static_cast<double>(s->aout.min) / ve::kAoutStepsPerVolt); return true;
  case kMaxValue: lua_pushnumber(state, static_cast<double>(s->aout.max) / ve::kAoutStepsPerVolt); return true;
  default: return false;
  }
}

// write callback: obj:set(index, value); StatisticState (6) and Load (7) are typed cells (module_logic typed_cells,
// Z-844).
bool write_aout(lua_State *state, int index)
{
  if (write_typed_cell(state, module_logic::typed_cells::kAnalogOut, index))
  {
    return true;
  }
  int slot = -1;
  SlotState *s = self_state(state, Kind::AnalogOut, slot);
  return s != nullptr && set_field(state, slot, *s, index, 3);
}

// Runs HoldValue (argument 3: optional ramp, `lua_type == LUA_TNUMBER` then `luaL_checkinteger`) or a
// switch method (argument 3: timeout, argument 4: optional ramp); false = not one of methods 6-9.
bool run_timer_method(lua_State *state, int slot, SlotState &s, int method)
{
  if (method == kHoldValue)
  {
    const bool has_ramp = lua_type(state, 3) == LUA_TNUMBER;
    const auto ramp = has_ramp ? static_cast<std::uint32_t>(luaL_checkinteger(state, 3)) : 0u;
    ve::analog_out_hold(s.aout, has_ramp, ramp);
    follow_output(state, slot, s, grenton::runtime::host_now(state));
    return true;
  }
  if (method < kSwitch || method > kSwitchOff)
  {
    return false;
  }
  const ve::AoutSwitch kind = method == kSwitch     ? ve::AoutSwitch::Toggle
                              : method == kSwitchOn ? ve::AoutSwitch::On
                                                    : ve::AoutSwitch::Off;
  const double timeout = luaL_checknumber(state, 3);
  const bool has_ramp = lua_type(state, 4) == LUA_TNUMBER;
  const double ramp = has_ramp ? luaL_checknumber(state, 4) : 0.0;
  after_value(state, slot, s, ve::analog_out_switch(s.aout, kind, timeout, has_ramp, ramp));
  return true;
}

// execute callback: methods 0-5 are the setters (argument 3 is the value), 6-9 the timer methods; every
// method returns nil like the CLU.
int execute_aout(lua_State *state)
{
  const auto method = static_cast<int>(luaL_checkinteger(state, 2));
  int slot = -1;
  SlotState *s = self_state(state, Kind::AnalogOut, slot);
  if (s != nullptr && method >= 0 && method <= kLastSetter)
  {
    set_field(state, slot, *s, method, 3);
  }
  else if (s != nullptr)
  {
    run_timer_method(state, slot, *s, method);
  }
  lua_pushnil(state);
  return 1;
}

// Control function (lAnalogOUTClass_Control, us:6892): the output of a Thermostat bound to this AnalogOUT sets
// the value from float `value * 400` with the events of a value change.
void control_aout(lua_State *state, int slot, float value)
{
  SlotState *s = slot_state(slot);
  if (s == nullptr || s->kind != Kind::AnalogOut)
  {
    return;
  }
  after_value(state, slot, *s, ve::analog_out_control(s->aout, value));
}

// seed callback: Load (7) starts as the float 0.0 (lmeasure_load ann:160280); the other cells as integers.
void seed_aout(grenton::runtime::FeatureCell &cell, int index)
{
  seed_typed_cell(cell, module_logic::typed_cells::kAnalogOut, index);
}

// construct callback: module SN, number and the lAnalogOUTClass_Init start values.
void construct_aout(lua_State *state, int slot)
{
  construct_value(state, slot, Kind::AnalogOut);
}

constexpr grenton::runtime::ClassPlugin kAnalogOut{
    .class_id = 13,
    .name = "AnalogOUT",
    .features = kAoutFeatures,
    .feature_count = sizeof kAoutFeatures / sizeof kAoutFeatures[0],
    .seed = &seed_aout,
    .write = &write_aout,
    .push = &push_aout,
    .execute = &execute_aout,
    .construct = &construct_aout,
    .control = &control_aout,
};

} // namespace

// Tick hook (one step of grenton::runtime::kLuaTimerStepMs = 100 ms, the LUATIMER_DELAY of the CLU
// on_timer, so the timers have a 100 ms resolution): every AnalogOUT runs its on_timer step, raises its events
// and starts its output towards a changed value.
void tick_analog_out(lua_State *state)
{
  // Table positions in slot order (slot_entry); the count is read again every step because a Lua event could
  // create an object.
  for (std::size_t i = 0; i < slot_count(); ++i)
  {
    int slot = -1;
    SlotState *s = slot_entry(i, slot);
    if (s == nullptr || s->kind != Kind::AnalogOut)
    {
      continue;
    }
    raise_plan(state, slot, ve::analog_out_tick(s->aout));
    follow_output(state, slot, *s, grenton::runtime::host_now(state));
  }
}

// The AnalogOUT plugin.
const grenton::runtime::ClassPlugin &analog_out_plugin()
{
  return kAnalogOut;
}

} // namespace modules_objects::value_io::detail

namespace modules_objects::value_io
{

// The AnalogOUT objects of module `sn`: the module side of the reset, the 0 V output reported when it changed.
void reset_module(lua_State *state, std::uint32_t sn)
{
  if (state == nullptr || sn == 0)
  {
    return;
  }
  // Table positions in slot order (detail::slot_entry), the count read again every step.
  for (std::size_t i = 0; i < detail::slot_count(); ++i)
  {
    int slot = -1;
    detail::SlotState *s = detail::slot_entry(i, slot);
    if (s != nullptr && s->kind == detail::Kind::AnalogOut && grenton::runtime::slot_address(state, slot) == sn &&
        grenton::value_events::analog_out_module_reset(s->aout))
    {
      detail::notify_analog_out(sn, grenton::runtime::slot_number(state, slot),
                                grenton::value_events::analog_out_output_volts(s->aout));
    }
  }
}

// Every AnalogOUT output follows its value up to `now_ms` (module ramp steps made up when the pass came late);
// true while one still differs from its value (not a reset one, which waits for a new value).
bool poll_analog_outputs(lua_State *state, std::uint32_t now_ms)
{
  if (state == nullptr)
  {
    return false;
  }
  bool ramping = false;
  // Table positions in slot order (detail::slot_entry): the outputs are followed and reported in the order of the
  // former slot scan; the count is read again every step.
  for (std::size_t i = 0; i < detail::slot_count(); ++i)
  {
    int slot = -1;
    detail::SlotState *s = detail::slot_entry(i, slot);
    // A reset module waits for a new value (it comes through a setter or the tick, which follow at once).
    if (s != nullptr && s->kind == detail::Kind::AnalogOut && s->aout.output != s->aout.value && !s->aout.module_lost)
    {
      detail::follow_output(state, slot, *s, now_ms);
      ramping = ramping || s->aout.output != s->aout.value;
    }
  }
  return ramping;
}

} // namespace modules_objects::value_io
