// Purpose: Timer logic shared by the CLU Timer v1 and the GATE Timer v2 (timer_core.h): the setters of Time and
// Mode, the methods Start, Stop and Pause and the countdown of LUATIMER_DELAY (100 ms, dump:281874).  The CLU
// behaviour comes from obj_timer_* of the CLU dump (dump:281596-282017); the GATE Timer has the same elements
// except Pause, OnPause, Value and the state 2 (docs/gate-modbus/modbus.md section 3).
//
// All functions run on the grenton task.

// <climits> before lua.hpp: ESP <limits.h> is missing LLONG_MAX which Lua 5.3 requires.
#include <climits>

#include "lua.hpp"

#include "timer/timer_core.h"

#include "class_catalog.h"
#include "clu_number.h"

namespace clu_objects::timer
{
namespace
{

// States (dump:281747): Start writes 1, Stop 0, Pause 2 (XML: Counting, Stopped, Paused).
constexpr std::int64_t kStateStopped = 0;
constexpr std::int64_t kStateCounting = 1;
constexpr std::int64_t kStatePaused = 2;
// Mode 1 restarts the countdown from Time (dump:282017, XML: Interval).
constexpr std::int64_t kModeInterval = 1;

// Time / Mode as uint32 like the CLU (dump:281596, luaL_checknumber + d2uiz, clu_number.h): negative and NaN give 0,
// 2^32 and above give 0xFFFFFFFF.
std::int64_t as_uint32(double raw)
{
  return static_cast<std::int64_t>(grenton::runtime::clu_d2uiz(raw));
}

// Raises the internal change vector of `slot` with `value` (L_TIMER_EVENT_VECTOR_CR, EVENT_ARGS_INT; Z-834).  The CLU's
// own handler on it, lClientClass_handleChangeEvent, does nothing (dump 392856, asm 0xcbd50 `MOVS R0, #0; BX LR`):
// client reports come from the polling tick; a script handler added to the vector still runs.
void raise_change(const TimerSpec &spec, lua_State *state, int slot, std::int64_t value)
{
  if (spec.change >= 0)
  {
    grenton::runtime::raise_event_with_int(state, slot, spec.change, value);
  }
}

// obj_timer_start (dump:9b8d4): starts counting `slot`; an interval of 0 resumes a pause with the remaining time.
void arm(const TimerSpec &spec, lua_State *state, int slot, std::int64_t interval)
{
  if (interval > 0)
  {
    spec.write_left(state, slot, interval);
  }
  grenton::runtime::set_slot_counting(state, slot, true);
}

// Stops the countdown of `slot` without changing its remaining value.
void disarm(lua_State *state, int slot)
{
  grenton::runtime::set_slot_counting(state, slot, false);
}

// Pause of a class that has it: a paused Timer resumes, a counting one pauses (OnPause); every call then raises the
// change vector with the state (lTimerClass_Pause dump 281804-281858).
void pause(const TimerSpec &spec, lua_State *state, int slot)
{
  std::int64_t now = 0;
  grenton::runtime::read_int_feature(state, slot, spec.state, now);
  if (now == kStatePaused)
  {
    grenton::runtime::write_int_feature(state, slot, spec.state, kStateCounting);
    arm(spec, state, slot, 0);
  }
  else if (now == kStateCounting)
  {
    grenton::runtime::write_int_feature(state, slot, spec.state, kStatePaused);
    disarm(state, slot);
    grenton::runtime::raise_event(state, slot, spec.on_pause);
  }
  std::int64_t after = 0;
  grenton::runtime::read_int_feature(state, slot, spec.state, after);
  raise_change(spec, state, slot, after);
}

// End of one countdown of `slot`: Interval re-arms, count-down stops; OnTimer fires only for a counting Timer, then
// the change vector with the time left (Time after an Interval re-arm, else 0; obj_timer_tick dump 282051).
void expire(const TimerSpec &spec, lua_State *state, int slot)
{
  disarm(state, slot);
  std::int64_t now = 0;
  grenton::runtime::read_int_feature(state, slot, spec.state, now);
  if (now != kStateCounting)
  {
    return;
  }
  std::int64_t mode = 0;
  grenton::runtime::read_int_feature(state, slot, spec.mode, mode);
  if (mode == kModeInterval)
  {
    std::int64_t time = 0;
    grenton::runtime::read_int_feature(state, slot, spec.time, time);
    arm(spec, state, slot, time);
  }
  else
  {
    grenton::runtime::write_int_feature(state, slot, spec.state, kStateStopped);
  }
  grenton::runtime::raise_event(state, slot, spec.on_timer);
  std::int64_t left = 0;
  spec.read_left(state, slot, left);
  raise_change(spec, state, slot, left);
}

} // namespace

// Updates Time or Mode from argument 3 and raises the change vector with the new value (lTimerClass_Time / _Mode
// dump 281600-281625); returns false for any other index so the host writes the cell.
bool write_time_or_mode(const TimerSpec &spec, lua_State *state, int index)
{
  if (index != spec.time && index != spec.mode)
  {
    return false;
  }
  const double raw = luaL_checknumber(state, 3);
  const int slot = grenton::runtime::self_slot(state);
  if (slot >= 0)
  {
    grenton::runtime::write_int_feature(state, slot, index, as_uint32(raw));
    raise_change(spec, state, slot, as_uint32(raw));
  }
  return true;
}

// Dispatches Start, Stop and Pause (only a class with Pause); each raises its event, then the change vector with the
// new state (lTimerClass_Start / _Stop dump 281768, 281804).  An unknown method does nothing.  Pushes nil.
int execute(const TimerSpec &spec, lua_State *state)
{
  const int method = static_cast<int>(luaL_checkinteger(state, 2));
  const int slot = grenton::runtime::self_slot(state);
  if (slot < 0)
  {
    lua_pushnil(state);
    return 1;
  }
  if (method == spec.start)
  {
    grenton::runtime::write_int_feature(state, slot, spec.state, kStateCounting);
    std::int64_t time = 0;
    grenton::runtime::read_int_feature(state, slot, spec.time, time);
    arm(spec, state, slot, time);
    grenton::runtime::raise_event(state, slot, spec.on_start);
    raise_change(spec, state, slot, kStateCounting);
  }
  else if (method == spec.stop)
  {
    grenton::runtime::write_int_feature(state, slot, spec.state, kStateStopped);
    disarm(state, slot);
    grenton::runtime::raise_event(state, slot, spec.on_stop);
    raise_change(spec, state, slot, kStateStopped);
  }
  else if (spec.pause >= 0 && method == spec.pause)
  {
    pause(spec, state, slot);
  }
  lua_pushnil(state);
  return 1;
}

// Walks the objects in creation order (slot_class is -1 past the last one); raised events are only queued, so the
// object list does not change during the walk.
void tick(const TimerSpec &spec, lua_State *state)
{
  const std::int64_t step = static_cast<std::int64_t>(grenton::runtime::kLuaTimerStepMs);
  for (int slot = 0;; ++slot)
  {
    const int cls = grenton::runtime::slot_class(state, slot);
    if (cls < 0)
    {
      break;
    }
    if (cls != spec.class_id || !grenton::runtime::slot_counting(state, slot))
    {
      continue;
    }
    std::int64_t value = 0;
    if (!spec.read_left(state, slot, value))
    {
      continue;
    }
    value = value > step ? value - step : 0;
    spec.write_left(state, slot, value);
    if (value == 0)
    {
      expire(spec, state, slot);
    }
  }
}

} // namespace clu_objects::timer
