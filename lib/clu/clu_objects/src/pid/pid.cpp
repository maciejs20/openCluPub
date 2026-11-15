// Purpose: PIDcontroller (class 14) plugin (see pid.h): Lua getters, setters and methods over the model of
// pid_core.cpp, the events it lists and the 100 ms timer.

// <climits> before lua.hpp: ESP limits.h lacks LLONG_MAX needed by Lua 5.3.
#include <climits>

#include "pid/pid.h"

#include "pid/pid_core.h"

#include "class_catalog.h"
#include "object_table.h"
#include "xml_tables.h"

#include "lua.hpp"

#include <cstdint>

namespace clu_objects::pid
{
namespace
{

using grenton::gen::object_PIDcontroller_v1::kClassId;
using grenton::gen::object_PIDcontroller_v1::kFeatures;
using grenton::gen::object_PIDcontroller_v1::kFeaturesCount;
using grenton::gen::object_PIDcontroller_v1::kName;

// Features of the Lua table img 0x21ecc (12 DutyCycle is not in the XML).
constexpr int kFeatControlOut = 0;
constexpr int kFeatState = 1;
constexpr int kFeatSetPoint = 2;
constexpr int kFeatKp = 3;
constexpr int kFeatKi = 4;
constexpr int kFeatKd = 5;
constexpr int kFeatSwitchTime = 6;
constexpr int kFeatAlpha = 7;
constexpr int kFeatGamma = 8;
constexpr int kFeatMode = 9;
constexpr int kFeatA = 10;
constexpr int kFeatB = 11;
constexpr int kFeatDutyCycle = 12;
// Methods of img 0x21eb8 (3 Pause is not in the XML).
constexpr int kMethodSource = 0;
constexpr int kMethodStart = 1;
constexpr int kMethodStop = 2;
constexpr int kMethodPause = 3;
// Argument of a set and of Source.
constexpr int kArg = 3;

// One controller object of the running script.
struct Controller
{
  Pid pid;
  std::int16_t slot = -1;
};

// Controllers keyed by Vm slot, in creation order; freed on reload.
object_table::ObjectTable<Controller> s_items{"pid", kPoolSize};

// Controller of the object in argument 1, or nullptr.
Controller *self_controller(lua_State *state)
{
  const int slot = grenton::runtime::self_slot(state);
  return slot < 0 ? nullptr : s_items.find(slot);
}

// Raises the events an operation listed, in its order (lua_cmd_system_event without arguments).
void raise(lua_State *state, const Controller &c, const Events &ev)
{
  for (std::uint8_t i = 0; i < ev.n; ++i)
  {
    grenton::runtime::raise_event(state, c.slot, ev.ev[i]);
  }
}

// Float pointer of a float feature (SetPoint, gains, Alpha, Gamma, A, B), nullptr for the others.
float *float_field(Pid &p, int index)
{
  switch (index)
  {
  case kFeatSetPoint:
    return &p.r;
  case kFeatKp:
    return &p.kp;
  case kFeatKi:
    return &p.ki;
  case kFeatKd:
    return &p.kd;
  case kFeatAlpha:
    return &p.alpha;
  case kFeatGamma:
    return &p.gamma;
  case kFeatA:
    return &p.a;
  case kFeatB:
    return &p.b;
  default:
    return nullptr;
  }
}

// Getter of class 14: integers for ControlOut, State, SwitchTime (seconds), Mode, DutyCycle; float numbers for the
// rest; -1 past the table.
int push_results(lua_State *state, int index)
{
  Controller *c = self_controller(state);
  if (c == nullptr)
  {
    return -1;
  }
  Pid &p = c->pid;
  if (const float *f = float_field(p, index))
  {
    lua_pushnumber(state, static_cast<lua_Number>(*f));
    return 1;
  }
  switch (index)
  {
  case kFeatControlOut:
    lua_pushinteger(state, p.outvalue);
    return 1;
  case kFeatState:
    lua_pushinteger(state, state_of(p));
    return 1;
  case kFeatSwitchTime:
    lua_pushinteger(state, static_cast<lua_Integer>(p.switchtime / 10u));
    return 1;
  case kFeatMode:
    lua_pushinteger(state, mode_of(p));
    return 1;
  case kFeatDutyCycle:
    lua_pushinteger(state, p.dutycycle);
    return 1;
  default:
    return -1;
  }
}

// Store of one setter: its code (0 = stored) for the features with codes, -1 for those without.
int store_feature(lua_State *state, Pid &p, int index, Events &ev)
{
  switch (index)
  {
  case kFeatSetPoint:
  case kFeatAlpha:
  case kFeatGamma:
    *float_field(p, index) = static_cast<float>(luaL_checknumber(state, kArg));
    ev.add(kEvInternal);
    return -1;
  case kFeatKp:
  case kFeatKi:
  case kFeatKd:
    // The mode check before the argument (ann:129717-129803): a refused set never reads it.
    return gain_refusal(p) != 0 ? gain_refusal(p)
                                : set_gain(p, *float_field(p, index), luaL_checknumber(state, kArg), ev);
  case kFeatSwitchTime:
    return set_switch_time(p, luaL_checknumber(state, kArg), ev);
  case kFeatMode:
    set_mode(p, luaL_checknumber(state, kArg), ev);
    return -1;
  case kFeatA:
  case kFeatB:
    // Mode and MODELLING checks before the argument (ann:129872-129935).
    return model_refusal(p) != 0 ? model_refusal(p)
                                 : set_model(p, *float_field(p, index), luaL_checknumber(state, kArg), ev);
  default:
    return -1;
  }
}

// Setter of class 14: nil, or the integer code of a refused value; ControlOut, State and DutyCycle are ignored (nil);
// -1 past the table.
int write_results(lua_State *state, int index)
{
  Controller *c = self_controller(state);
  if (c == nullptr || index < kFeatControlOut || index > kFeatDutyCycle)
  {
    return -1;
  }
  Events ev;
  const int code = store_feature(state, c->pid, index, ev);
  raise(state, *c, ev);
  if (code > 0)
  {
    lua_pushinteger(state, code);
  }
  else
  {
    lua_pushnil(state);
  }
  return 1;
}

// execute (img 0x21eb8): Source (luaL_checknumber: a nil source is a Lua error like the CLU, N-3), Start, Stop, Pause;
// every method answers nil.
int execute_method(lua_State *state)
{
  const lua_Integer method = luaL_checkinteger(state, 2);
  Controller *c = self_controller(state);
  if (c != nullptr)
  {
    Events ev;
    switch (method)
    {
    case kMethodSource:
      source(c->pid, luaL_checknumber(state, kArg), ev);
      break;
    case kMethodStart:
      start(c->pid, ev);
      break;
    case kMethodStop:
      stop(c->pid, ev);
      break;
    case kMethodPause:
      pause(c->pid, ev);
      break;
    default:
      break;
    }
    raise(state, *c, ev);
  }
  lua_pushnil(state);
  return 1;
}

// Pool check of OBJECT:new(14, ...): nil when 64 controllers exist.
bool reserve(lua_State *)
{
  return s_items.count() < kPoolSize;
}

// construct: a controller with the Create / Init defaults (State 0, Mode 2, stage 1).
void construct(lua_State *, int slot)
{
  Controller *c = s_items.find_or_create(slot);
  if (c != nullptr)
  {
    c->slot = static_cast<std::int16_t>(slot);
  }
}

// Plugin tick (100 ms = lua_timer_every_tick of Init): the timer step of every controller in creation order.
void tick(lua_State *state)
{
  for (std::size_t i = 0; i < s_items.count(); ++i)
  {
    Controller &c = *s_items.at(i);
    Events ev;
    timer_step(c.pid, ev);
    raise(state, c, ev);
  }
}

// Reset callback: the controllers of the old script are freed.
void reset()
{
  s_items.clear();
}

} // namespace

// Registers class 14, its tick and its reset.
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

} // namespace clu_objects::pid
