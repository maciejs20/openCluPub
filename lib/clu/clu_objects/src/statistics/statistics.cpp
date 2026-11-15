// Purpose: Statistics / StatisticsPulse (classes 47 / 48) plugin (see statistics.h): the Lua getters, setters and
// the method over the measurement context of measure.cpp.

// <climits> before lua.hpp: ESP limits.h lacks LLONG_MAX needed by Lua 5.3.
#include <climits>

#include "statistics/statistics.h"

#include "statistics/measure.h"

#include "class_catalog.h"
#include "object_table.h"
#include "xml_tables.h"

#include "lua.hpp"

#include <cstdint>

namespace clu_objects::statistics
{
namespace
{

namespace stat = grenton::gen::object_statistics_v1;
namespace pulse = grenton::gen::object_statistics_pulse_v1;

// Events: 0 OnValueChange (Value of class 47), 1 OnPulseTriggered.
constexpr int kEvValueChange = 0;
constexpr int kEvPulse = 1;
// Properties of img 0x2258c (one table for both classes) and the slot each type feature writes.
constexpr int kFeatValue = 0;
constexpr int kFeatState = 1;
constexpr int kFeatLoad = 2;
constexpr int kFeatTypePulse = 3;
constexpr int kFeatSubtypeGrid = 6;
constexpr int kFeatPulseValue = 10;
constexpr std::uint8_t kTypeSlot[] = {0, 0, 0, 2, 4, 5, 5, 6, 7, 8};
// Method 0 TriggerPulse: the value fed (s0 = 1.0) and the second value of the state-3 path (literal 0.0 at img
// 0xa6948).
constexpr int kMethodTrigger = 0;
constexpr float kPulseValue = 1.0f;
constexpr float kPulseSecond = 0.0f;
// Argument of a set.
constexpr int kArg = 3;

// One Statistics or StatisticsPulse object: Value (a double field of the device) and the measurement context.
struct Statistic
{
  Measure measure;
  double value = 0.0;
  std::int16_t slot = -1;
};

// Objects of both classes keyed by Vm slot, in creation order; freed on reload.
object_table::ObjectTable<Statistic> s_items{"statistics", kPoolSize};

// Object of argument 1, or nullptr.
Statistic *self_statistic(lua_State *state)
{
  const int slot = grenton::runtime::self_slot(state);
  return slot < 0 ? nullptr : s_items.find(slot);
}

// Host millisecond clock (the CLU _time_get of the time-weighted accumulators).
std::uint32_t now_ms(lua_State *state)
{
  return grenton::runtime::host_now(state);
}

// Value set (FUN_000a673c): only a Lua number; an equal value does nothing; an accepted value whose stored form
// differs from Value becomes Value with OnValueChange.
void set_value(lua_State *state, Statistic &s)
{
  if (lua_type(state, kArg) != LUA_TNUMBER)
  {
    return;
  }
  const double v = luaL_checknumber(state, kArg);
  if (v == s.value)
  {
    return;
  }
  float out = static_cast<float>(v);
  if (feed(s.measure, static_cast<float>(v), static_cast<float>(v), &out, now_ms(state)) &&
      static_cast<double>(out) != s.value)
  {
    s.value = static_cast<double>(out);
    grenton::runtime::raise_event(state, s.slot, kEvValueChange);
  }
}

// Getter of classes 47 / 48 (img 0x2258c); -1 past the table.
int push_results(lua_State *state, int index)
{
  const Statistic *s = self_statistic(state);
  if (s == nullptr)
  {
    return -1;
  }
  const Measure &m = s->measure;
  switch (index)
  {
  case kFeatValue:
    lua_pushnumber(state, s->value);
    return 1;
  case kFeatState:
    lua_pushinteger(state, m.state);
    return 1;
  case kFeatLoad:
    lua_pushnumber(state, static_cast<lua_Number>(m.load));
    return 1;
  case kFeatSubtypeGrid:
    lua_pushnumber(state, static_cast<lua_Number>(current_subtype(m)));
    return 1;
  case kFeatPulseValue:
    lua_pushnumber(state, static_cast<lua_Number>(pulse_value(m)));
    return 1;
  default:
    if (index >= kFeatTypePulse && index < kFeatPulseValue)
    {
      lua_pushnumber(state, static_cast<lua_Number>(current_type(m)));
      return 1;
    }
    return -1;
  }
}

// Setter of classes 47 / 48: every property answers nil; -1 past the table.
int write_results(lua_State *state, int index)
{
  Statistic *s = self_statistic(state);
  if (s == nullptr || index < kFeatValue || index > kFeatPulseValue)
  {
    return -1;
  }
  Measure &m = s->measure;
  if (index == kFeatValue)
  {
    set_value(state, *s);
  }
  else if (index == kFeatState)
  {
    set_state(m, luaL_checkinteger(state, kArg));
  }
  else if (index == kFeatLoad)
  {
    set_load(m, static_cast<float>(luaL_checknumber(state, kArg)));
  }
  else if (index == kFeatSubtypeGrid)
  {
    set_subtype(m, kTypeSlot[index], luaL_checkinteger(state, kArg));
  }
  else if (index != kFeatPulseValue)
  {
    set_type(m, kTypeSlot[index], luaL_checkinteger(state, kArg));
  }
  lua_pushnil(state);
  return 1;
}

// execute (img 0x22584): TriggerPulse feeds 1.0 (result ignored) and raises OnPulseTriggered on every call.
int execute_method(lua_State *state)
{
  const lua_Integer method = luaL_checkinteger(state, 2);
  Statistic *s = self_statistic(state);
  if (s != nullptr && method == kMethodTrigger)
  {
    feed(s->measure, kPulseValue, kPulseSecond, nullptr, now_ms(state));
    grenton::runtime::raise_event(state, s->slot, kEvPulse);
  }
  lua_pushnil(state);
  return 1;
}

// Pool check of OBJECT:new(47 or 48, ...): nil when 64 objects of both classes exist.
bool reserve(lua_State *)
{
  return s_items.count() < kPoolSize;
}

// construct (img 0xa66ee -> 0xc4704): the context with every type 21 and unit 7, time base now.
void construct(lua_State *state, int slot)
{
  Statistic *s = s_items.find_or_create(slot);
  if (s != nullptr)
  {
    s->slot = static_cast<std::int16_t>(slot);
    s->measure.time_ms = now_ms(state);
  }
}

// Reset callback: the objects of the old script are freed.
void reset()
{
  s_items.clear();
}

} // namespace

// Registers classes 47 and 48 (the same functions and pool, their own XML tables) and the reset.
bool register_plugin()
{
  grenton::runtime::ClassPlugin plugin{
      .class_id = stat::kClassId,
      .name = stat::kName,
      .features = stat::kFeatures,
      .feature_count = stat::kFeaturesCount,
      .write_results = &write_results,
      .execute = &execute_method,
      .construct = &construct,
      .push_results = &push_results,
      .reserve = &reserve,
  };
  if (!grenton::runtime::register_class(plugin))
  {
    return false;
  }
  plugin.class_id = pulse::kClassId;
  plugin.name = pulse::kName;
  plugin.features = pulse::kFeatures;
  plugin.feature_count = pulse::kFeaturesCount;
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_reset(&reset);
}

} // namespace clu_objects::statistics
