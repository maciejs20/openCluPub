// Purpose: Thermostat (class 18) control: the internal event handlers (run from the event queue of the runtime in
// their FIFO place, like the CLU Lua command queue; A-45 withdrawn in 0.2.26), reading the source
// (Termostat_getSourceValue N:120866), Start / Stop (N:121009, N:121054), the recalculation
// (lTermostatClass_handleInputChange N:121940) with the FanCoil gate and the fans, the output step and its events
// (N:120730), the output to the Control (FUN_000a461a N:120948), the 1 s poll (N:122070, N:122154) and the
// heat-up timer (FUN_000a5f9c N:121924).

#include "thermostat/thermostat_internal.h"

#include "lua_value/lua_value.h"
#include "scheduler/scheduler.h"

#include "class_catalog.h"

namespace clu_objects::thermostat::detail
{
namespace
{

namespace lg = logic;

// ONEW_SENSOR class and its Status feature (l1WireClass, F-36); the CONNECT status.
constexpr int kOneWireClass = 23;
constexpr std::uint32_t kOneWireStatus = 4;
constexpr lua_Integer kOneWireConnect = 1;
// Heat-up timer period after the first step: 60 000 ms (img 0xa5f78) in 100 ms plugin ticks.
constexpr std::uint16_t kHeatUpTicks = 60000 / grenton::runtime::kLuaTimerStepMs;
// Fixed-point scale of the input (last_value = in * 1000) and of the output.
constexpr float kStepsF = 1000.0f;

// Pushes the value of a string source (the stored {eval, last_val} table run without save_update): a number,
// else 0 (the status is OK for a table with eval).
float read_string_source(lua_State *state, const Binding &binding)
{
  lua_rawgeti(state, LUA_REGISTRYINDEX, binding.ref);
  const int table = lua_gettop(state);
  lua_value::get_value(state, table, false);
  const float value = lua_isnumber(state, -1) ? static_cast<float>(lua_tonumber(state, -1)) : 0.0f;
  lua_settop(state, table - 1);
  return value;
}

// Value of an object source: the event argument when the recalculation came from its own event (H-11), else
// its property getter (lua_tonumber of the answer).
float read_object_source(lua_State *state, const Binding &binding, const SourceArg *entry)
{
  if (entry != nullptr && entry->has_arg)
  {
    return entry->arg;
  }
  lua_value::push_property(state, binding.ref, binding.prop);
  const float value = static_cast<float>(lua_tonumberx(state, -1, nullptr));
  lua_pop(state, 1);
  return value;
}

// True when the object source is an ONEW_SENSOR whose Status is not CONNECT (the update is skipped).  A string
// source is never checked (hypothesis H-12).
bool one_wire_offline(lua_State *state, const Binding &binding)
{
  if (binding.kind != BindKind::Object || grenton::runtime::slot_class(state, binding.slot) != kOneWireClass)
  {
    return false;
  }
  lua_value::push_property(state, binding.ref, kOneWireStatus);
  const bool offline = lua_tointegerx(state, -1, nullptr) != kOneWireConnect;
  lua_pop(state, 1);
  return offline;
}

// Fan callback (img 0xa5fd0): a changed value or a forced one is stored and applied (1.0 / 0.0) to the fan.
void fan_callback(lua_State *state, Thermostat &th, const FanCall &call)
{
  const float value = call.on ? 1.0f : 0.0f;
  if (value == th.fan_out[call.fan] && !call.force)
  {
    return;
  }
  th.fan_out[call.fan] = value;
  apply_binding(state, th.fans[call.fan], value);
}

// Output step: the output event, CONTROL_OUTPUT = NEXT, then the value to the Control.
void output_step(lua_State *state, Thermostat &th, float out)
{
  const lg::OutEvent event = lg::output_event(out, th.control_output, th.off_event_on_init);
  if (event == lg::OutEvent::On)
  {
    grenton::runtime::raise_event(state, th.slot, kEvOutOn);
  }
  else if (event == lg::OutEvent::Off)
  {
    grenton::runtime::raise_event(state, th.slot, kEvOutOff);
  }
  th.control_output = th.control_output_next;
  apply_binding(state, th.control, out);
}

// Fan update of a recalculation: off-update or update with the set point, a resend when it answers 1.
void update_fans(lua_State *state, Thermostat &th, float sp)
{
  FanCalls calls;
  int resend = 0;
  if (!fan_coil_fan_wanted(th.coil))
  {
    resend = fan_off_update(th.fanc, calls);
  }
  else
  {
    th.fanc.target = sp;
    resend = fan_update(th.fanc, static_cast<float>(lg::fixed_to_double(th.last_value)), calls);
  }
  if (resend == 1)
  {
    fan_resend(th.fanc, calls);
  }
  apply_fan_calls(state, th, calls);
}

// Recalculation (handleInputChange): active, source value, 1-Wire and -255 filters, interpret, FanCoil gate and
// output step, off_event_on_init cleared after it (5.15.24), fans.
void recalculate(lua_State *state, Thermostat &th, const SourceArg *entry)
{
  float in = 0.0f;
  if ((th.flags & lg::kFlagActive) == 0 || !read_source(state, th, entry, in) || one_wire_offline(state, th.source) ||
      in == lg::kWrongTemperature)
  {
    return;
  }
  th.last_value = lg::float_to_u32(in * kStepsF);
  const float sp = set_point(th);
  const bool cooling = (th.flags & lg::kFlagCtrlDir) != 0;
  const float out = lg::interpret(th.before_hyst, th.skip_hyst, th.output_type == lg::kOutputAnalog, cooling, in, sp,
                                  th.hysteresis);
  th.fanc.direction = cooling;
  th.control_output_next = lg::float_to_u32(out * kStepsF);
  if (out != 0.0f)
  {
    fan_coil_control_on(th.coil);
    if (fan_coil_may_be_on(th.coil))
    {
      output_step(state, th, out);
    }
  }
  else
  {
    fan_coil_control_off(th.coil);
    if (fan_coil_may_be_off(th.coil))
    {
      output_step(state, th, out);
    }
  }
  th.off_event_on_init = false;
  update_fans(state, th, sp);
}

// Internal handler queued by queue_recalc: recalculates the thermostat `ctx` without a source argument.
void recalc_handler(lua_State *state, void *ctx, const grenton::runtime::EventArgs &)
{
  recalculate(state, *static_cast<Thermostat *>(ctx), nullptr);
}

// Heat-up timer of `th`: one step at 1 s, then every 60 s.
void heatup_timer(lua_State *state, Thermostat &th)
{
  th.heatup_ticks = static_cast<std::uint16_t>(th.heatup_ticks - 1);
  if (th.heatup_ticks != 0)
  {
    return;
  }
  th.heatup_ticks = kHeatUpTicks;
  if (lg::heatup_step(th.heatup_value, th.heatup_minutes))
  {
    notify(state, th);
  }
}

// Poll step 2: a pending output (Stop's 0) reaches the Control when the FanCoil allows it.
void poll_output(lua_State *state, Thermostat &th)
{
  if (th.control_output_next == th.control_output)
  {
    return;
  }
  const bool zero = th.control_output_next == 0;
  if ((zero && fan_coil_may_be_off(th.coil)) || (!zero && fan_coil_may_be_on(th.coil)))
  {
    output_step(state, th, static_cast<float>(lg::fixed_to_double(th.control_output_next)));
  }
}

// Poll step 3: the fans follow without a resend.
void poll_fans(lua_State *state, Thermostat &th)
{
  FanCalls calls;
  if (fan_coil_fan_wanted(th.coil))
  {
    th.fanc.target = set_point(th);
    fan_update(th.fanc, static_cast<float>(lg::fixed_to_double(th.last_value)), calls);
  }
  else
  {
    fan_off_update(th.fanc, calls);
  }
  apply_fan_calls(state, th, calls);
}

// Poll of one thermostat (FUN_000a6454).
void poll_one(lua_State *state, Thermostat &th)
{
  const bool active = (th.flags & lg::kFlagActive) != 0;
  fan_coil_set_on_off(th.coil, active);
  poll_output(state, th);
  poll_fans(state, th);
  fan_coil_kick(th.coil, grenton::runtime::host_now(state));
  if (!active || th.source.kind != BindKind::String)
  {
    return;
  }
  // A string source is evaluated with save_update; a changed value (NaN always) recalculates at once.
  lua_rawgeti(state, LUA_REGISTRYINDEX, th.source.ref);
  const int table = lua_gettop(state);
  const lua_value::GetResult result = lua_value::get_value(state, table, true);
  lua_settop(state, table - 1);
  if (result == lua_value::GetResult::NeedUpdate)
  {
    recalculate(state, th, nullptr);
  }
}

} // namespace

// Queues a recalculation of `th` behind the events already queued.
void queue_recalc(lua_State *state, Thermostat &th)
{
  grenton::runtime::queue_internal_event(state, &recalc_handler, &th);
}

// notifiy_on_value: only with a hidden Scheduler.
void notify(lua_State *state, Thermostat &th)
{
  if (th.hidden != nullptr)
  {
    queue_recalc(state, th);
  }
}

// Source value; false without a binding.
bool read_source(lua_State *state, const Thermostat &th, const SourceArg *entry, float &value)
{
  switch (th.source.kind)
  {
  case BindKind::String:
    value = read_string_source(state, th.source);
    return true;
  case BindKind::Object:
    value = read_object_source(state, th.source, entry);
    return true;
  default:
    return false;
  }
}

// Current set point with the hidden Scheduler value.
float set_point(const Thermostat &th)
{
  const bool has_schedule = th.hidden != nullptr;
  const float schedule = has_schedule ? scheduler::current_value(*th.hidden) : 0.0f;
  return lg::current_set_point(th.normal, th.holiday, th.flags, has_schedule, schedule, th.heatup_value);
}

// Termostat_Start: needs a Control and a source value; phase, ACTIVE, FanCoil / FanController on, OnStart.
bool start(lua_State *state, Thermostat &th)
{
  float in = 0.0f;
  if (th.control.kind == BindKind::None || !read_source(state, th, nullptr, in))
  {
    return false;
  }
  th.before_hyst = in < set_point(th);
  th.flags = static_cast<std::uint8_t>(th.flags | lg::kFlagActive);
  fan_coil_set_on_off(th.coil, true);
  fan_set_on_off(th.fanc, true);
  grenton::runtime::raise_event(state, th.slot, kEvStart);
  return true;
}

// Termostat_Stop: ACTIVE off, FanCoil / FanController off, next output 0, OnStop (the poll applies the 0).
void stop(lua_State *state, Thermostat &th)
{
  th.flags = static_cast<std::uint8_t>(th.flags & ~lg::kFlagActive);
  fan_coil_set_on_off(th.coil, false);
  fan_set_on_off(th.fanc, false);
  th.control_output_next = 0;
  grenton::runtime::raise_event(state, th.slot, kEvStop);
}

// set_new_point_value: hysteresis skipped once, phase from the old NORMAL, notify, OnChange on a change.
void new_point_value(lua_State *state, Thermostat &th, std::int32_t value)
{
  th.skip_hyst = true;
  th.before_hyst = value < th.normal;
  notify(state, th);
  if (value != th.normal)
  {
    grenton::runtime::raise_event(state, th.slot, kEvChange);
  }
}

// termostat_modeChanged: vector 7, phase = (float)last_value < set point * 1000.
void mode_changed(lua_State *state, Thermostat &th)
{
  grenton::runtime::raise_event(state, th.slot, kEvModeChanged);
  th.before_hyst = static_cast<float>(th.last_value) < set_point(th) * kStepsF;
}

// Output to a Control or fan binding: string with the first `%v` replaced by ReadableResult(out), or the
// control function of the object (its property index is not used).
void apply_binding(lua_State *state, const Binding &binding, float out)
{
  if (binding.kind == BindKind::Object)
  {
    grenton::runtime::control_object(state, binding.slot, out);
    return;
  }
  if (binding.kind != BindKind::String)
  {
    return;
  }
  const int base = lua_gettop(state);
  lua_rawgeti(state, LUA_REGISTRYINDEX, binding.ref);
  const char *text = lua_tostring(state, -1);
  const char *mark = lg::find_v(text);
  if (mark != nullptr)
  {
    char value[32];
    lg::readable_float(out, value, sizeof value);
    lua_pushlstring(state, text, static_cast<std::size_t>(mark - text));
    lua_pushstring(state, value);
    lua_pushstring(state, mark + 2);
    lua_concat(state, 3);
  }
  std::size_t len = 0;
  const char *expr = lua_tolstring(state, -1, &len);
  // An evaluation error is only logged on the CLU; it changes nothing here.
  lua_value::eval_string(state, expr, len);
  lua_settop(state, base);
}

// Applies the fan calls in order.
void apply_fan_calls(lua_State *state, Thermostat &th, const FanCalls &calls)
{
  for (int i = 0; i < calls.count; ++i)
  {
    fan_callback(state, th, calls.calls[i]);
  }
}

// Plugin tick: the heat-up timers in pool order.
void tick(lua_State *state)
{
  for (std::size_t i = 0; i < count(); ++i)
  {
    heatup_timer(state, *at(i));
  }
}

// Poll tick: every thermostat in pool order, active or not.
void poll_tick(lua_State *state)
{
  for (std::size_t i = 0; i < count(); ++i)
  {
    poll_one(state, *at(i));
  }
}

// Internal handlers, run from the event queue at the place of the event (before its Lua handlers): own vectors 1
// (OnStart), 7 (mode changed) and 9 (holiday set point) recalculate; vector 0 of every subscribed Source object
// recalculates with the event argument.
void observe_event(lua_State *state, int slot, int event, const grenton::runtime::EventArgs &args)
{
  SourceArg source;
  source.has_arg = args.kind != grenton::runtime::EventArgsKind::None;
  source.arg = args.kind == grenton::runtime::EventArgsKind::Int ? static_cast<float>(args.int_val)
                                                                 : static_cast<float>(args.float_val);
  for (std::size_t i = 0; i < count(); ++i)
  {
    Thermostat &th = *at(i);
    if (slot == th.slot && (event == kEvStart || event == kEvModeChanged || event == kEvHolidaySp))
    {
      recalculate(state, th, nullptr);
    }
    for (std::uint8_t k = 0; k < th.sub_count && event == 0; ++k)
    {
      if (th.subs[k] == slot)
      {
        recalculate(state, th, &source);
      }
    }
  }
}

} // namespace clu_objects::thermostat::detail
