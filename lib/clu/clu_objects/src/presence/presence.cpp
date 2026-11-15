// Purpose: PresenceSensor (class 40) plugin (see presence.h): Lua getters, setters and methods over the core of
// presence_core.cpp, the events and the 1000 ms object timer.

// <climits> before lua.hpp: ESP limits.h lacks LLONG_MAX needed by Lua 5.3.
#include <climits>

#include "presence/presence.h"

#include "presence/presence_core.h"

#include "class_catalog.h"
#include "clu/clu.h"
#include "object_table.h"
#include "object_timer.h"
#include "xml_tables.h"

#include "lua.hpp"

#include <cmath>
#include <cstdint>

namespace clu_objects::presence
{
namespace
{

using grenton::gen::object_presence_sensor_v2::kClassId;
using grenton::gen::object_presence_sensor_v2::kFeatures;
using grenton::gen::object_presence_sensor_v2::kFeaturesCount;
using grenton::gen::object_presence_sensor_v2::kName;

// Events (XML): OnStart, OnStop, OnSwitchOn, OnSwitchOff.
constexpr int kEvStart = 0;
constexpr int kEvStop = 1;
constexpr int kEvSwitchOn = 2;
constexpr int kEvSwitchOff = 3;
// Features (img 0x21f7c) and methods (img 0x21f64).
constexpr int kFeatTimeout = 0;
constexpr int kFeatState = 1;
constexpr int kFeatDetected = 2;
constexpr int kFeatTimeFromLast = 3;
constexpr int kFeatDelay = 4;
constexpr int kFeatLocked = 5;
constexpr int kFeatMode = 6;
constexpr int kMethodStart = 0;
constexpr int kMethodStop = 1;
constexpr int kMethodDetect = 2;
constexpr int kMethodUndetect = 3;
constexpr int kMethodSwitchLocked = 4;
// Object timer of lPresenceSensor_Construct: every 1000 ms (img 0x21f60).
constexpr std::uint32_t kTimerPeriodMs = 1000;
// Argument of a set.
constexpr int kArg = 3;

// One sensor object of the running script.
struct Sensor
{
  Core core;
  grenton::runtime::ObjectTimer timer;
  std::int16_t slot = -1;
};

// Sensors keyed by Vm slot, in creation order; freed on reload.
object_table::ObjectTable<Sensor> s_items{"presence", kPoolSize};

// Sensor of the object in argument 1, or nullptr.
Sensor *self_sensor(lua_State *state)
{
  const int slot = grenton::runtime::self_slot(state);
  return slot < 0 ? nullptr : s_items.find(slot);
}

// CLU RTC seconds now (0 without a clock hook).
std::uint32_t now_seconds(lua_State *state)
{
  std::uint32_t now = 0;
  clu::rtc_seconds(state, now);
  return now;
}

// Raises OnSwitchOn / OnSwitchOff for the result of a lock change or a kick.
void raise_switch(lua_State *state, const Sensor &s, Result result)
{
  if (result == Result::SwitchOn)
  {
    grenton::runtime::raise_event(state, s.slot, kEvSwitchOn);
  }
  else if (result == Result::SwitchOff)
  {
    grenton::runtime::raise_event(state, s.slot, kEvSwitchOff);
  }
}

// Timeout / DetectionDelay set: lround of luaL_checknumber, a negative value stored as 0.
std::uint32_t seconds_arg(lua_State *state)
{
  const long long v = std::llround(luaL_checknumber(state, kArg));
  return v < 0 ? 0u : static_cast<std::uint32_t>(v);
}

// Getter of class 40 (img 0x21f7c); -1 for indexes past the table.
int push_results(lua_State *state, int index)
{
  const Sensor *s = self_sensor(state);
  if (s == nullptr)
  {
    return -1;
  }
  const Core &c = s->core;
  switch (index)
  {
  case kFeatTimeout:
    lua_pushinteger(state, static_cast<lua_Integer>(c.timeout));
    return 1;
  case kFeatState:
    lua_pushinteger(state, c.enabled ? 1 : 0);
    return 1;
  case kFeatDetected:
    lua_pushinteger(state, c.enabled && c.detected ? 1 : 0);
    return 1;
  case kFeatTimeFromLast:
    lua_pushinteger(state, c.enabled && c.was_detected ? static_cast<lua_Integer>(c.time_from_last) : 0);
    return 1;
  case kFeatDelay:
    lua_pushinteger(state, static_cast<lua_Integer>(c.delay));
    return 1;
  case kFeatLocked:
    lua_pushinteger(state, c.locked ? 1 : 0);
    return 1;
  case kFeatMode:
    lua_pushinteger(state, c.mode);
    return 1;
  default:
    return -1;
  }
}

// Setter of State (1): a non-zero integer starts the sensor with OnStart (every such set); 0 does nothing.
void set_state(lua_State *state, Sensor &s)
{
  if (luaL_checkinteger(state, kArg) != 0)
  {
    start(s.core);
    grenton::runtime::raise_event(state, s.slot, kEvStart);
  }
}

// Setter of Mode (6): the low byte of the integer; only 0 and 1 are stored (and end a held input).
void set_mode(lua_State *state, Sensor &s)
{
  const auto mode = static_cast<std::uint8_t>(luaL_checkinteger(state, kArg));
  if (mode == kModeImpulse || mode == kModeState)
  {
    s.core.mode = mode;
    s.core.impulse_high = false;
  }
}

// Setter of class 40: nil for the writable features, integer 0 for the read-only 2 and 3; -1 past the table.
int write_results(lua_State *state, int index)
{
  Sensor *s = self_sensor(state);
  if (s == nullptr)
  {
    return -1;
  }
  switch (index)
  {
  case kFeatTimeout:
    s->core.timeout = seconds_arg(state);
    break;
  case kFeatState:
    set_state(state, *s);
    break;
  case kFeatDetected:
  case kFeatTimeFromLast:
    lua_pushinteger(state, 0);
    return 1;
  case kFeatDelay:
    s->core.delay = seconds_arg(state);
    break;
  case kFeatLocked:
    raise_switch(state, *s, set_locked(s->core, luaL_checkinteger(state, kArg) != 0, now_seconds(state)));
    break;
  case kFeatMode:
    set_mode(state, *s);
    break;
  default:
    return -1;
  }
  lua_pushnil(state);
  return 1;
}

// execute (img 0x21f64): Start and Stop raise their event on every call; every method answers nil.
int execute_method(lua_State *state)
{
  const lua_Integer method = luaL_checkinteger(state, 2);
  Sensor *s = self_sensor(state);
  if (s != nullptr)
  {
    switch (method)
    {
    case kMethodStart:
      start(s->core);
      grenton::runtime::raise_event(state, s->slot, kEvStart);
      break;
    case kMethodStop:
      stop(s->core);
      grenton::runtime::raise_event(state, s->slot, kEvStop);
      break;
    case kMethodDetect:
      raise_switch(state, *s, kick(s->core, now_seconds(state)));
      break;
    case kMethodUndetect:
      undetect(s->core, now_seconds(state));
      break;
    case kMethodSwitchLocked:
      raise_switch(state, *s, switch_locked(s->core, now_seconds(state)));
      break;
    default:
      break;
    }
  }
  lua_pushnil(state);
  return 1;
}

// Pool check of OBJECT:new(40, ...): nil when 64 sensors exist.
bool reserve(lua_State *)
{
  return s_items.count() < kPoolSize;
}

// construct: the sensor with the CLU defaults and its 1000 ms timer.
void construct(lua_State *, int slot)
{
  Sensor *s = s_items.find_or_create(slot);
  if (s != nullptr)
  {
    s->slot = static_cast<std::int16_t>(slot);
    s->timer.start(kTimerPeriodMs);
  }
}

// Plugin tick (100 ms): the 1 s timers in creation order; Update ending a presence raises OnSwitchOff.
void tick(lua_State *state)
{
  for (std::size_t i = 0; i < s_items.count(); ++i)
  {
    Sensor &s = *s_items.at(i);
    if (s.timer.step() && update(s.core, now_seconds(state)) == Result::SwitchOff)
    {
      grenton::runtime::raise_event(state, s.slot, kEvSwitchOff);
    }
  }
}

// Reset callback: the sensors of the old script are freed.
void reset()
{
  s_items.clear();
}

} // namespace

// Registers class 40, its tick and its reset.
bool register_plugin()
{
  const grenton::runtime::ClassPlugin plugin{
      .class_id = kClassId,
      .name = kName,
      .features = kFeatures,
      .feature_count = kFeaturesCount,
      .write_results = &write_results,
      .execute = &execute_method,
      .construct = &construct,
      .push_results = &push_results,
      .reserve = &reserve,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_tick(&tick) &&
         grenton::runtime::register_reset(&reset);
}

} // namespace clu_objects::presence
