#pragma once

// Purpose: internal state and functions of the Thermostat plugin (class 18), shared by its source files:
// thermostat.cpp (registration, features, methods), thermostat_bindings.cpp (Source, Control, fans),
// thermostat_control.cpp (recalculation, output, poll, internal handlers, heat-up timer) and thermostat_store.cpp
// (persisted record).  Not an API for the rest of the firmware: that is thermostat.h.
// Grenton task only (Lua, plugin ticks, event observer, settings hooks).
// Invariants: one Thermostat per OBJECT:new(18) up to kPoolSize, allocated when created and freed on reload;
// pool_index is the creation order (persistence key); set points and outputs are kept as the CLU integers.

// <climits> before lua.hpp: ESP limits.h lacks LLONG_MAX needed by Lua 5.3.
#include <climits>

#include "thermostat/fan_coil.h"
#include "thermostat/fan_controller.h"
#include "thermostat/thermo_logic.h"

#include "class_catalog.h"

#include "lua.hpp"

#include <cstddef>
#include <cstdint>

namespace clu_objects::scheduler
{
struct Instance;
} // namespace clu_objects::scheduler

namespace clu_objects::thermostat::detail
{

// Kind of a Source, Control or fan binding (type 0 object / 1 string of the CLU, plus none).
enum class BindKind : std::uint8_t
{
  None,
  Object,
  String,
};

// One binding: object slot and property index, and a registry reference (the source object userdata, the
// {eval, last_val} table of a string Source, the text of a string Control or fan).
struct Binding
{
  BindKind kind = BindKind::None;
  std::int16_t slot = -1;
  std::uint32_t prop = 0;
  int ref = LUA_NOREF;
};

// Argument of a recalculation started by the vector-0 event of the source object: its first event argument when it
// carried one (hypothesis H-11).
struct SourceArg
{
  bool has_arg = false;
  float arg = 0.0f;
};

// One Thermostat (VIRT_DEVICE_TERMOSTAT, Create/Init defaults of N:121876-121898).
struct Thermostat
{
  ~Thermostat();

  std::int32_t normal = logic::kDefaultNormal;
  std::int32_t holiday = logic::kDefaultHoliday;
  std::uint32_t hysteresis = logic::kDefaultHysteresis;
  std::uint32_t control_output = 0;
  std::uint32_t control_output_next = 0;
  std::uint32_t last_value = 0;
  Binding source;
  Binding control;
  Binding fans[3];
  float fan_out[3] = {0.0f, 0.0f, 0.0f};
  FanCoil coil;
  FanController fanc;
  scheduler::Instance *hidden = nullptr;
  // Slots whose vector 0 recalculates this thermostat (every Source object bound, hypothesis H-10).
  std::int16_t *subs = nullptr;
  std::uint8_t sub_count = 0;
  std::uint8_t sub_cap = 0;
  std::int16_t slot = -1;
  std::uint8_t pool_index = 0;
  std::uint8_t flags = 0;
  std::uint8_t output_type = 0;
  std::uint16_t heatup_value = 0;
  std::uint16_t heatup_minutes = 0;
  // 100 ms ticks left to the next heat-up step (1000 ms after Init, then every 60 000 ms).
  std::uint16_t heatup_ticks = 0;
  bool before_hyst = true;
  bool skip_hyst = false;
  bool off_event_on_init = false;
  bool was_updated = false;
};

// Event vectors of class 18 (XML object_thermostat_v2 and the internal ones of Init, N:121876).
inline constexpr int kEvChange = 0;
inline constexpr int kEvStart = 1;
inline constexpr int kEvStop = 2;
inline constexpr int kEvOutOn = 3;
inline constexpr int kEvOutOff = 4;
inline constexpr int kEvHolidayOn = 5;
inline constexpr int kEvHolidayOff = 6;
inline constexpr int kEvModeChanged = 7;
inline constexpr int kEvStateSet = 8;
inline constexpr int kEvHolidaySp = 9;
// Argument index of obj:set(index, value) and of execute(method, ...).
inline constexpr int kArg = 3;

// --- thermostat.cpp ---
// Thermostat of Vm slot `slot`, or nullptr.
Thermostat *find(int slot);
// Every Thermostat in pool order: count and the one at `i`.
std::size_t count();
Thermostat *at(std::size_t i);
// Hidden Scheduler of `th`, created on the first need (nullptr when the Scheduler pool is full, A-36).
scheduler::Instance *hidden_scheduler(lua_State *state, Thermostat &th);

// --- thermostat_control.cpp ---
// Queues a recalculation of `th` in the event queue of the runtime (an internal handler of the CLU Lua command
// queue, run in its FIFO place after the current call).
void queue_recalc(lua_State *state, Thermostat &th);
// notifiy_on_value: vector 0 of the hidden Scheduler, i.e. a queued recalculation when it exists.
void notify(lua_State *state, Thermostat &th);
// Reads the source (Termostat_getSourceValue); false = no value.  `entry` carries a source event argument.
bool read_source(lua_State *state, const Thermostat &th, const SourceArg *entry, float &value);
// Current set point (float).
float set_point(const Thermostat &th);
// Termostat_Start / Termostat_Stop.
bool start(lua_State *state, Thermostat &th);
void stop(lua_State *state, Thermostat &th);
// set_new_point_value with the new NORMAL `value` (the caller stores it afterwards).
void new_point_value(lua_State *state, Thermostat &th, std::int32_t value);
// termostat_modeChanged: vector 7 and the hysteresis phase from the last input.
void mode_changed(lua_State *state, Thermostat &th);
// Drives a Control or fan binding (string with `%v`, or the control function of the object) with `out`.
void apply_binding(lua_State *state, const Binding &binding, float out);
// Applies the fan calls of the FanController to the fan bindings.
void apply_fan_calls(lua_State *state, Thermostat &th, const FanCalls &calls);
// Plugin tick (heat-up timer) and poll tick (ClientsPollInterval).
void tick(lua_State *state);
void poll_tick(lua_State *state);
// Internal subscription to the events of every object (observer of the runtime, run from the event queue).
void observe_event(lua_State *state, int slot, int event, const grenton::runtime::EventArgs &args);

// --- thermostat_bindings.cpp ---
// Setters of Source (0), Control (1) and fans 15..17 (`fan` 0..2); each pushes its one result.
int set_source(lua_State *state, Thermostat &th);
int set_control(lua_State *state, Thermostat &th, int fan);
// Adds `slot` to the vector-0 subscriptions of `th`; false without memory.
bool subscribe(Thermostat &th, int slot);

// --- thermostat_store.cpp ---
// save_or_restore_termostat_data: first call restores or stores (true = stored), later calls update.
bool save_or_restore(Thermostat &th);
// store_only_when_was_updated.
void store_if_updated(Thermostat &th);

} // namespace clu_objects::thermostat::detail
