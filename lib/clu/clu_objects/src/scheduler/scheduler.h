#pragma once

// Purpose: Scheduler / Harmonogram virtual object (class 16) of CLU 5.15.24 and the hidden Scheduler every
// Thermostat creates for its Data, Min and Max: one pool of 64 for both kinds (creation order = pool index =
// persistence key), the 10 s timer, Data / State / Value / Min / Max, Start / Stop, the events OnHarmonogram (0,
// raw slot value), OnStart (1), OnStop (2) and the internal change vector 3, and the persistence of the Data
// text and state in a:\SETTINGS.USR (type HARM, keyed by the pool index; MD5 of the initial Data, first-update rule,
// object_settings/settings_usr.h).
// Grenton task only (Lua, plugin ticks).
// Invariants: at most kPoolSize instances per script (standalone + hidden), memory taken per instance when it
// is created and freed on script reload; a hidden instance has no Lua object and reports its vector 0 to its
// owner instead of raising Lua events.

#include <cstddef>
#include <cstdint>

struct lua_State;

namespace clu_objects::scheduler
{

// Grenton class number of the Scheduler.
inline constexpr int kClassId = 16;
// Scheduler pool of the CLU (`lHarmonogram_get_id`, N:119740: `0x3f < i`): standalone and hidden ones together.
inline constexpr std::size_t kPoolSize = 64;

// One Scheduler (opaque outside the module).
struct Instance;

// Owner callback of a hidden Scheduler: its vector 0 (OnHarmonogram, notifiy_on_value) happened.
using NotifyFn = void (*)(lua_State *state, void *owner);

// Registers class 16, its tick and reset.  false when the catalogue refuses one of them.
bool register_plugin();

// Frees every instance on script reload (the pool starts empty); the records stay in the SETTINGS.USR list.
void reset();

// Creates a hidden Scheduler (lHarmonogramClass_New from lTermostat_GetHarmonogram) for `owner`: the next pool
// index, Init (RUNNING, position - 1, 10 s timer).  nullptr when the pool is full or there is no memory.
Instance *create_hidden(lua_State *state, NotifyFn notify, void *owner);

// Data feature of `inst` (lHarmonogramClass_Data): get pushes the text; set reads argument 3 and pushes nil or
// the integer error code.  Returns the number of pushed values (1).
int data_access(lua_State *state, Instance &inst, bool set);

// Min (`max` false) or Max feature of `inst`: get pushes the float; set takes luaL_checknumber of argument 3 as
// a float, raises the change vector and pushes nil.  Returns 1.
int limit_access(lua_State *state, Instance &inst, bool set, bool max);

// Value formula of the current raw slot value of `inst` (lHarmonogramClass__val), whatever the state.
float current_value(const Instance &inst);

} // namespace clu_objects::scheduler
