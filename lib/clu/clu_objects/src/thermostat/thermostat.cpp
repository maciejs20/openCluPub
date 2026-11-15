// Purpose: Thermostat (class 18) plugin: object creation in the pool of 64, the getters and setters of features
// 0..25, the methods and the hidden Scheduler (lTermostatClass_* of CLU 5.15.24, property table img 0x23434).
// Recalculation, output and poll live in thermostat_control.cpp, bindings in thermostat_bindings.cpp, the
// persisted record in thermostat_store.cpp.

#include "thermostat/thermostat.h"

#include "thermostat/thermostat_internal.h"

#include "scheduler/scheduler.h"

#include "class_catalog.h"
#include "object_table.h"
#include "xml_tables.h"

namespace clu_objects::thermostat
{
namespace detail
{
namespace
{

using grenton::gen::object_thermostat_v2::kFeatures;
using grenton::gen::object_thermostat_v2::kFeaturesCount;
using grenton::gen::object_thermostat_v2::kName;
namespace lg = logic;

// Features of the property table (img 0x23434, 26 entries; 15..25 are the FanCoil / FanController ones).
enum Feature : int
{
  kSource = 0,
  kControl = 1,
  kOutputType = 2,
  kPointValue = 3,
  kHolidayValue = 4,
  kHysteresis = 5,
  kState = 6,
  kDirection = 7,
  kMode = 8,
  kData = 9,
  kMin = 10,
  kMax = 11,
  kTargetTemp = 12,
  kControlOut = 13,
  kCurrentTemp = 14,
  kFanLow = 15,
  kFanHigh = 17,
  kFanMode = 18,
  kSwitchDelay = 19,
  kProtectOn = 20,
  kProtectOff = 21,
  kFanOut = 22,
  kMediumDelta = 23,
  kHighDelta = 24,
  kFanHyst = 25,
};

// Methods (img 0xa5a2e..0xa5bea).
enum Method : int
{
  kStart = 0,
  kStop = 1,
  kIncrease = 2,
  kDecrease = 3,
  kHeatUp = 4,
  kHolidayStart = 5,
  kHolidayStop = 6,
  kAutoStart = 7,
  kAutoStop = 8,
};

// Mode set values (lTermostatClass_Mode).
constexpr std::uint32_t kModeManual = 0;
constexpr std::uint32_t kModeHoliday = 1;
constexpr std::uint32_t kModeAuto = 2;
constexpr std::uint32_t kModeHeatUp = 3;
// One degree in set point steps (Increase/DecreaseDegree).
constexpr std::int32_t kDegree = 1000;
// Heat-up timer: first step 1000 ms after Init (img 0xa5f78), in 100 ms plugin ticks.
constexpr std::uint16_t kHeatUpFirstTicks = 1000 / grenton::runtime::kLuaTimerStepMs;
// Integer codes of OutputType set (lTermostatClass_OutputType) and of a failed Start.
constexpr int kCodeNotNumber = 1;
constexpr int kCodeOutOfRange = 2;
constexpr int kCodeStartFailed = 1;
// Seconds per millisecond of the delay features (ms / 1000.0).
constexpr double kMsPerSecond = 1000.0;

// Thermostats of the running script keyed by Vm slot, in creation (pool) order.
object_table::ObjectTable<Thermostat> s_items{"thermostat", kPoolSize};
// Dashboard flag since the last script load (grenton task only).
bool s_scheduler_missing = false;

// Lua number at stack `index` as lua_tonumberx gives it (0 for a non-number).
double to_number(lua_State *state, int index)
{
  return static_cast<double>(lua_tonumberx(state, index, nullptr));
}

// Pushes a fixed-point value x / 1000 as a Lua number.
int push_fixed(lua_State *state, double x)
{
  lua_pushnumber(state, static_cast<lua_Number>(lg::fixed_to_double(x)));
  return 1;
}

// Pushes nil (the answer of most setters).
int push_nil(lua_State *state)
{
  lua_pushnil(state);
  return 1;
}

// Hidden Scheduler owner callback: its vector 0 queues a recalculation of the thermostat (internal event).
void on_hidden_value(lua_State *state, void *owner)
{
  queue_recalc(state, *static_cast<Thermostat *>(owner));
}

// --- getters ---

// Getters of the FanCoil / FanController features 18..25; -1 for other indexes.
int push_fan_feature(lua_State *state, const Thermostat &th, int index)
{
  switch (index)
  {
  case kFanMode:
    // (uint32)(mode - 1): mode 0 gives 4294967295.
    lua_pushnumber(state, static_cast<lua_Number>(static_cast<std::uint32_t>(th.coil.mode) - 1u));
    return 1;
  case kSwitchDelay:
    lua_pushnumber(state, static_cast<lua_Number>(th.coil.lead) / kMsPerSecond);
    return 1;
  case kProtectOn:
    lua_pushnumber(state, static_cast<lua_Number>(th.coil.protect_on) / kMsPerSecond);
    return 1;
  case kProtectOff:
    lua_pushnumber(state, static_cast<lua_Number>(th.coil.protect_off) / kMsPerSecond);
    return 1;
  case kFanOut:
    lua_pushnumber(state, static_cast<lua_Number>(th.fanc.speed));
    return 1;
  case kMediumDelta:
    lua_pushnumber(state, static_cast<lua_Number>(th.fanc.medium));
    return 1;
  case kHighDelta:
    lua_pushnumber(state, static_cast<lua_Number>(th.fanc.high));
    return 1;
  case kFanHyst:
    lua_pushnumber(state, static_cast<lua_Number>(th.fanc.hyst));
    return 1;
  default:
    return -1;
  }
}

// CurrentTemp: the source value as a float, no result when it cannot be read (lTermostatClass_CurrTemp).
int push_current_temp(lua_State *state, const Thermostat &th)
{
  float value = 0.0f;
  if (!read_source(state, th, nullptr, value))
  {
    return 0;
  }
  lua_pushnumber(state, static_cast<lua_Number>(value));
  return 1;
}

// Data (lTermostatClass_Data, N:121623) get and set: persistence first update, hidden Scheduler, its Data; a
// successful set after the first update (or one that stored a new record) sets AUTO and starts.
int data_access(lua_State *state, Thermostat &th, bool set)
{
  const bool first_update = !th.was_updated;
  const bool stored = save_or_restore(th);
  if (first_update && (th.flags & lg::kFlagActive) != 0)
  {
    th.off_event_on_init = true;
  }
  scheduler::Instance *hidden = hidden_scheduler(state, th);
  // Scheduler pool full: no hidden Scheduler, Data answers nil (A-36).
  if (hidden == nullptr)
  {
    return push_nil(state);
  }
  if (!set)
  {
    return scheduler::data_access(state, *hidden, false);
  }
  scheduler::data_access(state, *hidden, true);
  if (!lua_isnil(state, -1))
  {
    return 1;
  }
  lua_pop(state, 1);
  if (!first_update || stored)
  {
    th.flags = static_cast<std::uint8_t>(th.flags | lg::kFlagAuto);
    start(state, th);
  }
  return push_nil(state);
}

// Min / Max through the hidden Scheduler (creates it); nil without one (A-36).
int limit_access(lua_State *state, Thermostat &th, bool set, bool max)
{
  scheduler::Instance *hidden = hidden_scheduler(state, th);
  if (hidden == nullptr)
  {
    return push_nil(state);
  }
  return scheduler::limit_access(state, *hidden, set, max);
}

// Getters of the scalar features 2..8, 12, 13; -1 for other indexes.
int push_scalar(lua_State *state, const Thermostat &th, int index)
{
  switch (index)
  {
  case kOutputType:
    lua_pushinteger(state, th.output_type == lg::kOutputAuto ? -1 : th.output_type);
    return 1;
  case kPointValue:
    return push_fixed(state, static_cast<double>(th.normal));
  case kHolidayValue:
    return push_fixed(state, static_cast<double>(th.holiday));
  case kHysteresis:
    return push_fixed(state, static_cast<double>(th.hysteresis));
  case kState:
    lua_pushinteger(state, (th.flags & lg::kFlagActive) != 0 ? 1 : 0);
    return 1;
  case kDirection:
    lua_pushinteger(state, (th.flags & lg::kFlagCtrlDir) != 0 ? 1 : 0);
    return 1;
  case kMode:
    lua_pushinteger(state, lg::mode_of(th.flags, th.heatup_value));
    return 1;
  case kTargetTemp:
    lua_pushnumber(state, static_cast<lua_Number>(set_point(th)));
    return 1;
  case kControlOut:
    return push_fixed(state, static_cast<double>(th.control_output));
  default:
    return -1;
  }
}

// Getter of class 18: the CLU answer of feature `index`; -1 for an index outside the table.
int push_results(lua_State *state, int index)
{
  Thermostat *th = find(grenton::runtime::self_slot(state));
  if (th == nullptr)
  {
    return -1;
  }
  // Source, Control and the fan bindings always read nil.
  if (index == kSource || index == kControl || (index >= kFanLow && index <= kFanHigh))
  {
    return push_nil(state);
  }
  if (index == kData)
  {
    return data_access(state, *th, false);
  }
  if (index == kMin || index == kMax)
  {
    return limit_access(state, *th, false, index == kMax);
  }
  if (index == kCurrentTemp)
  {
    return push_current_temp(state, *th);
  }
  const int scalar = push_scalar(state, *th, index);
  return scalar >= 0 ? scalar : push_fan_feature(state, *th, index);
}

// --- setters ---

// OutputType set: a non-number type -> 1, outside -1..1 -> 2, -1 stores AUTO.
int set_output_type(lua_State *state, Thermostat &th)
{
  if (lua_type(state, kArg) != LUA_TNUMBER)
  {
    lua_pushinteger(state, kCodeNotNumber);
    return 1;
  }
  const std::int32_t value = lg::double_to_i32(to_number(state, kArg));
  if (value > 1 || value < -1)
  {
    lua_pushinteger(state, kCodeOutOfRange);
    return 1;
  }
  th.output_type = value == -1 ? lg::kOutputAuto : static_cast<std::uint8_t>(value);
  return push_nil(state);
}

// PointValue set: checknumber, new point value, NORMAL, store.
int set_point_value(lua_State *state, Thermostat &th)
{
  const std::int32_t value = lg::point_to_fixed(static_cast<double>(luaL_checknumber(state, kArg)));
  new_point_value(state, th, value);
  th.normal = value;
  store_if_updated(th);
  return push_nil(state);
}

// HolidayModeValue set: tonumber, HOLIDAY, store; in holiday the phase from the last input and vector 9.
int set_holiday_value(lua_State *state, Thermostat &th)
{
  th.holiday = lg::holiday_to_fixed(to_number(state, kArg));
  store_if_updated(th);
  if ((th.flags & lg::kFlagHoliday) != 0)
  {
    // Compared unsigned like the CLU (last_value is uint32).
    th.before_hyst = th.last_value < static_cast<std::uint32_t>(th.holiday);
    grenton::runtime::raise_event(state, th.slot, kEvHolidaySp);
  }
  return push_nil(state);
}

// State set: vector 8 with the integer; 0 stops, 1 starts (code 1 when it fails), other values nothing.
int set_state(lua_State *state, Thermostat &th)
{
  const std::int32_t value = lg::double_to_i32(to_number(state, kArg));
  grenton::runtime::raise_event_with_int(state, th.slot, kEvStateSet, value);
  if (value == 0)
  {
    stop(state, th);
    store_if_updated(th);
  }
  else if (value == 1)
  {
    if (!start(state, th))
    {
      lua_pushinteger(state, kCodeStartFailed);
      return 1;
    }
    store_if_updated(th);
  }
  return push_nil(state);
}

// ControlDirection set: checknumber as uint32, 1 = cooling (CTRL_DIR and FanController direction), mode changed.
int set_direction(lua_State *state, Thermostat &th)
{
  const bool cooling = lg::double_to_u32(static_cast<double>(luaL_checknumber(state, kArg))) == 1;
  th.flags = static_cast<std::uint8_t>(cooling ? (th.flags | lg::kFlagCtrlDir) : (th.flags & ~lg::kFlagCtrlDir));
  th.fanc.direction = cooling;
  mode_changed(state, th);
  return push_nil(state);
}

// Mode 0 / 2: OnHolidayModeOff when holiday was on, heat-up cleared.
void leave_holiday(lua_State *state, Thermostat &th)
{
  if ((th.flags & lg::kFlagHoliday) != 0)
  {
    grenton::runtime::raise_event(state, th.slot, kEvHolidayOff);
  }
  th.heatup_value = 0;
}

// Mode 3: heat-up value (argument 4) and minutes (argument 5, (int16)(int)); false for 0 minutes.
bool mode_heat_up(Thermostat &th, lua_State *state)
{
  const auto minutes = static_cast<std::uint16_t>(
      static_cast<std::int16_t>(lg::double_to_i32(to_number(state, kArg + 2))));
  const std::uint16_t value = lg::heatup_to_fixed(to_number(state, kArg + 1));
  if (minutes == 0)
  {
    return false;
  }
  th.heatup_minutes = minutes;
  th.heatup_value = value;
  notify(state, th);
  return true;
}

// Mode set (N:121538): the CLU switch on the value compared unsigned; mode changed except Mode 3 with 0 min.
int set_mode(lua_State *state, Thermostat &th)
{
  const auto value = static_cast<std::uint32_t>(lg::double_to_i32(to_number(state, kArg)));
  if (value == kModeManual)
  {
    leave_holiday(state, th);
    th.flags = static_cast<std::uint8_t>(th.flags & ~(lg::kFlagAuto | lg::kFlagHoliday));
    store_if_updated(th);
    new_point_value(state, th, th.normal);
  }
  else if (value == kModeHoliday)
  {
    th.flags = static_cast<std::uint8_t>(th.flags | lg::kFlagHoliday);
    th.heatup_value = 0;
    store_if_updated(th);
    grenton::runtime::raise_event(state, th.slot, kEvHolidayOn);
  }
  else if (value == kModeAuto && th.hidden != nullptr)
  {
    leave_holiday(state, th);
    th.flags = static_cast<std::uint8_t>((th.flags & ~lg::kFlagHoliday) | lg::kFlagAuto);
    store_if_updated(th);
    notify(state, th);
  }
  else if (value == kModeHeatUp && !mode_heat_up(th, state))
  {
    return push_nil(state);
  }
  mode_changed(state, th);
  return push_nil(state);
}

// Setters of the FanCoil / FanController features 18..25; -1 for other indexes.
int set_fan_feature(lua_State *state, Thermostat &th, int index)
{
  switch (index)
  {
  case kFanMode:
  {
    const auto mode = static_cast<std::uint8_t>(lg::double_to_u32(to_number(state, kArg)) + 1u);
    FanCalls calls;
    fan_coil_set_mode(th.coil, mode);
    fan_set_mode(th.fanc, mode, calls);
    apply_fan_calls(state, th, calls);
    return push_nil(state);
  }
  case kSwitchDelay:
    th.coil.lead = lg::double_to_u32(to_number(state, kArg) * kMsPerSecond);
    return push_nil(state);
  case kProtectOn:
    th.coil.protect_on = lg::double_to_u32(to_number(state, kArg) * kMsPerSecond);
    return push_nil(state);
  case kProtectOff:
    th.coil.protect_off = lg::double_to_u32(to_number(state, kArg) * kMsPerSecond);
    return push_nil(state);
  case kFanOut:
    return push_nil(state);
  case kMediumDelta:
    // The delta setters read the top of the stack (lua_tonumberx(L, -1)).
    fan_set_medium(th.fanc, static_cast<float>(to_number(state, -1)));
    return push_nil(state);
  case kHighDelta:
    fan_set_high(th.fanc, static_cast<float>(to_number(state, -1)));
    return push_nil(state);
  case kFanHyst:
    fan_set_hysteresis(th.fanc, static_cast<float>(to_number(state, -1)));
    return push_nil(state);
  default:
    return -1;
  }
}

// Setters of the scalar features 2..8; -1 for other indexes.
int set_scalar(lua_State *state, Thermostat &th, int index)
{
  switch (index)
  {
  case kOutputType:
    return set_output_type(state, th);
  case kPointValue:
    return set_point_value(state, th);
  case kHolidayValue:
    return set_holiday_value(state, th);
  case kHysteresis:
    th.hysteresis = lg::hysteresis_to_fixed(to_number(state, kArg));
    return push_nil(state);
  case kState:
    return set_state(state, th);
  case kDirection:
    return set_direction(state, th);
  case kMode:
    return set_mode(state, th);
  default:
    return -1;
  }
}

// Setter of class 18: the CLU answer of feature `index`; -1 for an index outside the table.
int write_results(lua_State *state, int index)
{
  Thermostat *th = find(grenton::runtime::self_slot(state));
  if (th == nullptr)
  {
    return -1;
  }
  if (index == kSource)
  {
    return set_source(state, *th);
  }
  if (index == kControl || (index >= kFanLow && index <= kFanHigh))
  {
    return set_control(state, *th, index == kControl ? -1 : index - kFanLow);
  }
  if (index == kData)
  {
    return data_access(state, *th, true);
  }
  if (index == kMin || index == kMax)
  {
    return limit_access(state, *th, true, index == kMax);
  }
  // TargetTemp, ControlOutValue and CurrentTemp ignore a set.
  if (index == kTargetTemp || index == kControlOut || index == kCurrentTemp)
  {
    return push_nil(state);
  }
  const int scalar = set_scalar(state, *th, index);
  return scalar >= 0 ? scalar : set_fan_feature(state, *th, index);
}

// --- methods ---

// HeatUp(value, minutes): (uint16)(int) minutes; 0 minutes does nothing; else value, minutes and notify.
void heat_up(lua_State *state, Thermostat &th)
{
  const std::uint16_t value = lg::heatup_to_fixed(to_number(state, kArg));
  const auto minutes = static_cast<std::uint16_t>(lg::double_to_i32(to_number(state, kArg + 1)));
  if (minutes == 0)
  {
    return;
  }
  th.heatup_value = value;
  th.heatup_minutes = minutes;
  notify(state, th);
}

// Holiday and auto mode methods 5..8.
void mode_method(lua_State *state, Thermostat &th, int method)
{
  if (method == kHolidayStart)
  {
    th.flags = static_cast<std::uint8_t>(th.flags | lg::kFlagHoliday);
    store_if_updated(th);
    grenton::runtime::raise_event(state, th.slot, kEvHolidayOn);
    mode_changed(state, th);
  }
  else if (method == kHolidayStop)
  {
    th.flags = static_cast<std::uint8_t>(th.flags & ~lg::kFlagHoliday);
    store_if_updated(th);
    grenton::runtime::raise_event(state, th.slot, kEvHolidayOff);
    mode_changed(state, th);
  }
  else if (method == kAutoStart && th.hidden != nullptr)
  {
    th.flags = static_cast<std::uint8_t>(th.flags | lg::kFlagAuto);
    store_if_updated(th);
    mode_changed(state, th);
    notify(state, th);
  }
  else if (method == kAutoStop)
  {
    th.flags = static_cast<std::uint8_t>(th.flags & ~lg::kFlagAuto);
    store_if_updated(th);
    new_point_value(state, th, th.normal);
    mode_changed(state, th);
  }
}

// execute(method, ...): Start answers 1 when it fails, every other method nil.
int execute_method(lua_State *state)
{
  const int method = static_cast<int>(luaL_checkinteger(state, 2));
  Thermostat *th = find(grenton::runtime::self_slot(state));
  if (th == nullptr)
  {
    return push_nil(state);
  }
  switch (method)
  {
  case kStart:
    if (!start(state, *th))
    {
      lua_pushinteger(state, kCodeStartFailed);
      return 1;
    }
    store_if_updated(*th);
    break;
  case kStop:
    stop(state, *th);
    store_if_updated(*th);
    break;
  case kIncrease:
  case kDecrease:
  {
    // No store here: the change reaches the record with the next store.
    const std::int32_t value = th->normal + (method == kIncrease ? kDegree : -kDegree);
    new_point_value(state, *th, value);
    th->normal = value;
    break;
  }
  case kHeatUp:
    heat_up(state, *th);
    break;
  default:
    mode_method(state, *th, method);
    break;
  }
  return push_nil(state);
}

// Pool check of OBJECT:new(18 or 46, ...): nil when 64 thermostats of both classes exist.
bool reserve(lua_State *)
{
  return s_items.count() < kPoolSize;
}

// construct: a new thermostat with the Create / Init defaults and the heat-up timer armed.
void construct(lua_State *, int slot)
{
  const std::size_t pool = s_items.count();
  Thermostat *th = s_items.find_or_create(slot);
  if (th == nullptr)
  {
    return;
  }
  th->slot = static_cast<std::int16_t>(slot);
  th->pool_index = static_cast<std::uint8_t>(pool);
  th->heatup_ticks = kHeatUpFirstTicks;
}

} // namespace

// Releases the subscription list (the registry references die with the Lua state).
Thermostat::~Thermostat()
{
  object_table::release(subs);
}

// Thermostat of Vm slot `slot`.
Thermostat *find(int slot)
{
  return slot < 0 ? nullptr : s_items.find(slot);
}

// Number of thermostats.
std::size_t count()
{
  return s_items.count();
}

// Thermostat at pool position `i`.
Thermostat *at(std::size_t i)
{
  return s_items.at(i);
}

// Hidden Scheduler, created on the first Data / Min / Max access.
scheduler::Instance *hidden_scheduler(lua_State *state, Thermostat &th)
{
  if (th.hidden == nullptr)
  {
    th.hidden = scheduler::create_hidden(state, &on_hidden_value, &th);
    s_scheduler_missing = s_scheduler_missing || th.hidden == nullptr;
  }
  return th.hidden;
}

} // namespace detail

// Frees every thermostat of the old script.
void reset()
{
  detail::s_items.clear();
  detail::s_scheduler_missing = false;
}

// A thermostat found the Scheduler pool full since the last load.
bool scheduler_missing()
{
  return detail::s_scheduler_missing;
}

// Registers class 18 and class 46 (MultiFanACThermostat) with the ticks, reset and event observer (the record goes
// through settings_usr).
bool register_plugin()
{
  const grenton::runtime::ClassPlugin plugin{
      .class_id = kClassId,
      .name = detail::kName,
      .features = detail::kFeatures,
      .feature_count = detail::kFeaturesCount,
      .write_results = &detail::write_results,
      .execute = &detail::execute_method,
      .construct = &detail::construct,
      .push_results = &detail::push_results,
      .reserve = &detail::reserve,
  };
  // MultiFanACThermostat (46): FUN_000a4a84 (N:121194) builds it with the method table, the property table and the
  // Init of class 18; only the class byte differs.  Same functions, same pool of 64 (FUN_000a5f1c).
  grenton::runtime::ClassPlugin multi_fan = plugin;
  multi_fan.class_id = kMultiFanClassId;
  multi_fan.name = grenton::gen::object_multi_fan_ac_thermostat_v1::kName;
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_class(multi_fan) &&
         grenton::runtime::register_tick(&detail::tick) &&
         grenton::runtime::register_poll_tick(&detail::poll_tick) && grenton::runtime::register_reset(&reset) &&
         grenton::runtime::register_event_observer(&detail::observe_event);
}

} // namespace clu_objects::thermostat
