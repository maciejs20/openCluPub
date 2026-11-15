// Purpose: Timer plugin (class 6, object_timer_v1.xml): indices, the Value cell as the time left and the pool of the
// CLU; the countdown and the methods are in timer_core.cpp (shared with the GATE Timer).
// The CLU keeps its Timers in a pool of 64 (lTimerClass_Create, 5.15.24 N:114156: `0x3f < i` -> NULL): the 65th
// OBJECT:new(6) is nil (F-75, R-1) and every created Timer is ticked every LUATIMER_DELAY (100 ms).
//
// All functions run on the grenton task.

// <climits> before lua.hpp: ESP <limits.h> is missing LLONG_MAX which Lua 5.3 requires.
#include <climits>

#include "lua.hpp"

#include "timer/timer.h"
#include "timer/timer_core.h"

#include "class_catalog.h"
#include "xml_tables.h"

#include <cstdint>
#include <cstring>

namespace clu_objects::timer
{
namespace
{

using grenton::gen::object_timer_v1::kClassId;
using grenton::gen::object_timer_v1::kEvents;
using grenton::gen::object_timer_v1::kEventsCount;
using grenton::gen::object_timer_v1::kFeatures;
using grenton::gen::object_timer_v1::kFeaturesCount;
using grenton::gen::object_timer_v1::kMethods;
using grenton::gen::object_timer_v1::kMethodsCount;
using grenton::gen::object_timer_v1::kName;

// Timer pool of the CLU (lTimerClass_Create N:114156, TTIMER_TIMERS_COUNT = 64, F-75).
constexpr int kPoolSize = 64;

// Timers created by the running script (pool places taken); reset at every script load.
int s_pool_used = 0;

// Looks up the XML index of the feature with the given name; returns -1 when not found.
int feature_index(const char *name)
{
  for (std::size_t i = 0; i < kFeaturesCount; ++i)
  {
    if (kFeatures[i].name != nullptr && std::strcmp(kFeatures[i].name, name) == 0)
    {
      return kFeatures[i].index;
    }
  }
  return -1;
}

// Looks up the XML index of the execute-method with the given name; returns -1 when not found.
int method_index(const char *name)
{
  for (std::size_t i = 0; i < kMethodsCount; ++i)
  {
    if (kMethods[i].name != nullptr && kMethods[i].call != nullptr && std::strcmp(kMethods[i].name, name) == 0 &&
        std::strcmp(kMethods[i].call, "execute") == 0)
    {
      return kMethods[i].index;
    }
  }
  return -1;
}

// Looks up the XML address of the event with the given name; returns -1 when not found.
int event_address(const char *name)
{
  for (std::size_t i = 0; i < kEventsCount; ++i)
  {
    if (kEvents[i].name != nullptr && std::strcmp(kEvents[i].name, name) == 0)
    {
      return kEvents[i].address;
    }
  }
  return -1;
}

const int kValue = feature_index("Value");

// Time left of `slot` from its Value cell (the CLU keeps it there: obj:get(3) shows it).
bool read_value(lua_State *state, int slot, std::int64_t &left)
{
  return grenton::runtime::read_int_feature(state, slot, kValue, left);
}

// Writes the time left of `slot` into its Value cell.
void write_value(lua_State *state, int slot, std::int64_t left)
{
  grenton::runtime::write_int_feature(state, slot, kValue, left);
}

// Internal change vector L_TIMER_EVENT_VECTOR_CR (4, not in the XML; lTimerClass_* dump 281600-282051, Z-834).
constexpr int kChangeVector = 4;

const TimerSpec kSpec{
    .class_id = kClassId,
    .time = feature_index("Time"),
    .mode = feature_index("Mode"),
    .state = feature_index("State"),
    .start = method_index("Start"),
    .stop = method_index("Stop"),
    .pause = method_index("Pause"),
    .on_timer = event_address("OnTimer"),
    .on_start = event_address("OnStart"),
    .on_stop = event_address("OnStop"),
    .on_pause = event_address("OnPause"),
    .change = kChangeVector,
    .read_left = &read_value,
    .write_left = &write_value,
};

// Returns true when all feature, method and event indices were resolved at startup.
bool indexes_ready()
{
  return kSpec.time >= 0 && kSpec.mode >= 0 && kSpec.state >= 0 && kValue >= 0 && kSpec.start >= 0 &&
         kSpec.stop >= 0 && kSpec.pause >= 0 && kSpec.on_timer >= 0 && kSpec.on_start >= 0 && kSpec.on_stop >= 0 &&
         kSpec.on_pause >= 0;
}

// ClassPlugin::write callback: Time or Mode as uint32 (timer_core); false for other indices.
bool write_feature(lua_State *state, int index)
{
  return write_time_or_mode(kSpec, state, index);
}

// ClassPlugin::execute callback: Start, Stop and Pause (timer_core).
int execute_method(lua_State *state)
{
  return execute(kSpec, state);
}

// Tick callback: one 100 ms step of every counting Timer (timer_core).
void tick_all(lua_State *state)
{
  tick(kSpec, state);
}

// Pool check of OBJECT:new(6, ...): nil when 64 Timers exist.
bool reserve(lua_State *)
{
  return s_pool_used < kPoolSize;
}

// construct: takes a pool place.
void construct(lua_State *, int)
{
  s_pool_used += 1;
}

// Reset callback (new script): the pool starts empty, like the CLU after its restart.
void reset_pool()
{
  s_pool_used = 0;
}

} // namespace

// Registers the Timer class plugin and its tick callback.  Returns false when the class id
// is already taken or the feature table is incomplete.
bool register_plugin()
{
  if (!indexes_ready())
  {
    return false;
  }
  const grenton::runtime::ClassPlugin plugin{
      .class_id = kClassId,
      .name = kName,
      .features = kFeatures,
      .feature_count = kFeaturesCount,
      .write = &write_feature,
      .execute = &execute_method,
      .construct = &construct,
      .reserve = &reserve,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_tick(&tick_all) &&
         grenton::runtime::register_reset(&reset_pool);
}

} // namespace clu_objects::timer
