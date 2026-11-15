// Purpose: GATE Timer (class 6 of CLU_GATE_MODBUS, object_gate_timer_v2.xml, docs/gate-modbus/modbus.md section 3):
// the CLU Timer logic (timer_core) without Pause, OnPause and the Value feature, which the v2 table does not have.
// The time left is kept in a hidden per-object block taken at the first non-zero Start (object_table, on demand)
// and freed on every script load.  No pool of its own: GATE objects share the board's object slots (A-65).
// Only from the grenton task.

// <climits> before lua.hpp: ESP <limits.h> is missing LLONG_MAX which Lua 5.3 requires.
#include <climits>

#include "lua.hpp"

#include "gate_objects.h"

#include "class_catalog.h"
#include "gate_tables.h"
#include "object_table.h"
#include "timer/timer_core.h"

#include <cstdint>
#include <cstring>

namespace gate_objects
{
namespace
{

namespace gen = grenton::gen::object_gate_timer_v2;

// Time left of one GATE Timer in ms.
struct TimerLeft
{
  std::uint32_t left_ms = 0;
};

// Hidden time-left blocks by object slot (at most one per slot of the Vm).
object_table::ObjectTable<TimerLeft> s_left{"gate timer", static_cast<std::size_t>(grenton::runtime::kVmSlotCap)};

// Looks up the index of feature `name` in the v2 table; -1 when missing.
int feature(const char *name)
{
  for (std::size_t i = 0; i < gen::kFeaturesCount; ++i)
  {
    if (std::strcmp(gen::kFeatures[i].name, name) == 0)
    {
      return gen::kFeatures[i].index;
    }
  }
  return -1;
}

// Looks up the index of execute method `name` in the v2 table; -1 when missing.
int method(const char *name)
{
  for (std::size_t i = 0; i < gen::kMethodsCount; ++i)
  {
    if (std::strcmp(gen::kMethods[i].name, name) == 0 && std::strcmp(gen::kMethods[i].call, "execute") == 0)
    {
      return gen::kMethods[i].index;
    }
  }
  return -1;
}

// Looks up the address of event `name` in the v2 table; -1 when missing.
int event(const char *name)
{
  for (std::size_t i = 0; i < gen::kEventsCount; ++i)
  {
    if (std::strcmp(gen::kEvents[i].name, name) == 0)
    {
      return gen::kEvents[i].address;
    }
  }
  return -1;
}

// Time left of `slot`: 0 without a block, like the zero Value cell of a CLU Timer started with Time 0.  Always true.
bool read_left(lua_State *, int slot, std::int64_t &left)
{
  const TimerLeft *block = s_left.find(slot);
  left = block != nullptr ? block->left_ms : 0;
  return true;
}

// Writes the time left of `slot`, taking its block at the first write; without memory nothing is kept and the Timer
// reads 0 left (it fires on the next step).
void write_left(lua_State *, int slot, std::int64_t left)
{
  TimerLeft *block = s_left.find_or_create(slot);
  if (block != nullptr)
  {
    block->left_ms = static_cast<std::uint32_t>(left);
  }
}

// Indices of v2; Pause and OnPause stay -1 (the class has none).
const clu_objects::timer::TimerSpec kSpec{
    .class_id = gen::kClassId,
    .time = feature("Time"),
    .mode = feature("Mode"),
    .state = feature("State"),
    .start = method("Start"),
    .stop = method("Stop"),
    .pause = -1,
    .on_timer = event("OnTimer"),
    .on_start = event("OnStart"),
    .on_stop = event("OnStop"),
    .on_pause = -1,
    .read_left = &read_left,
    .write_left = &write_left,
};

// True when every element of v2 the logic needs was found.
bool indexes_ready()
{
  return kSpec.time >= 0 && kSpec.mode >= 0 && kSpec.state >= 0 && kSpec.start >= 0 && kSpec.stop >= 0 &&
         kSpec.on_timer >= 0 && kSpec.on_start >= 0 && kSpec.on_stop >= 0;
}

// ClassPlugin::write: Time or Mode as uint32 (timer_core); false for other indices.
bool write_feature(lua_State *state, int index)
{
  return clu_objects::timer::write_time_or_mode(kSpec, state, index);
}

// ClassPlugin::execute: Start and Stop (timer_core); Pause (2) does nothing, the v2 class has no such method.
int execute_method(lua_State *state)
{
  return clu_objects::timer::execute(kSpec, state);
}

// Tick: one 100 ms step of every counting GATE Timer.
void tick_all(lua_State *state)
{
  clu_objects::timer::tick(kSpec, state);
}

// Reset callback (new script): every hidden block is freed.
void reset_blocks()
{
  s_left.clear();
}

} // namespace

// Registers class 6 with the v2 table, its tick and its reset.
bool register_timer()
{
  if (!indexes_ready())
  {
    return false;
  }
  const grenton::runtime::ClassPlugin plugin{
      .class_id = gen::kClassId,
      .name = gen::kName,
      .features = gen::kFeatures,
      .feature_count = gen::kFeaturesCount,
      .write = &write_feature,
      .execute = &execute_method,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_tick(&tick_all) &&
         grenton::runtime::register_reset(&reset_blocks);
}

} // namespace gate_objects
