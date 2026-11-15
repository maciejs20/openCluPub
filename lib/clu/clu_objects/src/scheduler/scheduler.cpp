// Purpose: Scheduler / Harmonogram (class 16) plugin of CLU 5.15.24 and the hidden Scheduler of the Thermostat:
// pool of 64, Init and the 10 s timer, Data / State / Value / Min / Max, Start / Stop, events and the persisted
// Data record (behaviour of lHarmonogramClass_* N:119740-120115 and img 0xa2d44-0xa31c8; see scheduler.h).

// <climits> before lua.hpp: ESP limits.h lacks LLONG_MAX needed by Lua 5.3.
#include <climits>

#include "scheduler/scheduler.h"

#include "scheduler/schedule_rule.h"

#include "class_catalog.h"
#include "clu/clu.h"
#include "object_settings/object_settings.h"
#include "object_settings/settings_usr.h"
#include "object_table.h"
#include "xml_tables.h"

#include "lua.hpp"

#include <cstdio>
#include <cstring>
#include <ctime>

namespace clu_objects::scheduler
{

// One Scheduler (VIRT_DEVICE_HARMONOGRAM): the decoded rule, the Data text, Min/Max, the item fields VALUE and
// CURPOS, the state and the first-update flag; `slot` is the Vm slot of a standalone object, -1 for a hidden one.
struct Instance
{
  Rule rule;
  char data[kDataLen + 1] = {};
  float min = 0.0f;
  float max = 0.0f;
  std::uint32_t value = 0;
  std::int32_t curpos = 0;
  NotifyFn notify = nullptr;
  void *owner = nullptr;
  std::int16_t slot = -1;
  std::uint8_t pool_index = 0;
  std::uint8_t state = 0;
  std::uint8_t timer_ticks = 0;
  bool was_updated = false;
};

namespace
{

using grenton::gen::object_scheduler_v1::kFeatures;
using grenton::gen::object_scheduler_v1::kFeaturesCount;
using grenton::gen::object_scheduler_v1::kName;

// States (LHARMONOGRAM_STATE_*).
constexpr std::uint8_t kStopped = 0;
constexpr std::uint8_t kRunning = 1;
// Event vectors: OnHarmonogram, OnStart, OnStop and the internal change vector (L_HARMONOGRAM_EVENT_VECTOR_CR).
constexpr int kEvHarmonogram = 0;
constexpr int kEvStart = 1;
constexpr int kEvStop = 2;
constexpr int kEvChange = 3;
// Features (img 0x20e74: Data, State, Value, Min, Max) and methods (img 0x20e68: Start, Stop).
constexpr int kFeatData = 0;
constexpr int kFeatState = 1;
constexpr int kFeatValue = 2;
constexpr int kFeatMin = 3;
constexpr int kFeatMax = 4;
constexpr int kMethodStart = 0;
constexpr int kMethodStop = 1;
// Timer of Init: every 10 000 ms (lua_timer_every_ms, img 0xa30d4) in steps of the 100 ms plugin tick.
constexpr std::uint32_t kTimerPeriodMs = 10000;
constexpr std::uint8_t kTimerTicks = static_cast<std::uint8_t>(kTimerPeriodMs / grenton::runtime::kLuaTimerStepMs);
static_assert(kTimerPeriodMs / grenton::runtime::kLuaTimerStepMs <= 255, "timer ticks fit uint8");
// Argument of Data set (argument 3 of obj:set(0, s) and of Thermostat:set(9, s)).
constexpr int kArg = 3;

// Record of type HARM 0x10 in a:\SETTINGS.USR (set_size 1368): str_data[1351] at data +16 (hashed, FUN_000c5b8c
// N:147737 hashes 0x547 bytes), the state at +1367.
constexpr std::uint16_t kRecordDataOffset = 16;
constexpr std::uint16_t kRecordStateOffset = 1367;
// Largest hex payload of an old settings line (two digits per Data byte) with its terminator.
constexpr std::size_t kLegacyPayloadCap = kDataLen * 2 + 2;

// Instances of the running script keyed by pool index (creation order); freed on reload.
object_table::ObjectTable<Instance> s_instances{"scheduler", kPoolSize};
// Pool indexes taken by the running script (standalone and hidden).
std::size_t s_pool_used = 0;

// Week position of the CLU RTC now; the clock from 0 (1970) without any clock hook.
int now_position(lua_State *state)
{
  std::tm local{};
  if (!clu::rtc_local_time(state, local))
  {
    const std::time_t zero = 0;
    localtime_r(&zero, &local);
  }
  return position(local);
}

// Raises vector `vector` of `inst`: Lua events of a standalone object (OnHarmonogram with the raw value as an
// integer, hypothesis H-5), the owner callback for vector 0 of a hidden one.
void emit(lua_State *state, const Instance &inst, int vector)
{
  if (inst.slot >= 0)
  {
    if (vector == kEvHarmonogram)
    {
      grenton::runtime::raise_event_with_int(state, inst.slot, vector, static_cast<std::int64_t>(inst.value));
    }
    else
    {
      grenton::runtime::raise_event(state, inst.slot, vector);
    }
    return;
  }
  if (vector == kEvHarmonogram && inst.notify != nullptr)
  {
    inst.notify(state, inst.owner);
  }
}

// Migration of an old text line (0.2.20-0.2.25, NEW-13): Data and state of the line when its FNV-1a hash equals the
// hash of the om.lua Data now.  The block for the hex payload lives only for this call.
bool legacy_values(const Instance &inst, char *data, std::uint8_t &obj_state)
{
  char key[8];
  std::snprintf(key, sizeof key, "%u", static_cast<unsigned>(inst.pool_index));
  auto *payload = static_cast<char *>(object_table::allocate_zeroed(kLegacyPayloadCap, "scheduler_hex"));
  if (payload == nullptr)
  {
    return false;
  }
  std::uint32_t hash = 0;
  int state_val = 0;
  std::size_t n = 0;
  const bool found = object_settings::legacy_find(kClassId, key, hash, state_val, payload,
                                                  kLegacyPayloadCap) &&
                     hash == object_settings::compute_baseline_hash(inst.data, 0) &&
                     object_settings::hex_decode(payload, data, kDataLen, n);
  object_table::release(payload);
  if (!found)
  {
    return false;
  }
  data[n] = '\0';
  obj_state = state_val == kRunning ? kRunning : kStopped;
  return true;
}

// l_module_store_or_restore_harmonogram: at the first update a record with the same hash gives Data and state back
// (no events), otherwise the om.lua values are stored with their hash; later updates store Data and state.
void save_or_restore(Instance &inst)
{
  object_settings::Field fields[2] = {
      {inst.data, kRecordDataOffset, sizeof inst.data},
      {&inst.state, kRecordStateOffset, sizeof inst.state},
  };
  if (inst.was_updated || !object_settings::legacy_active())
  {
    object_settings::store_or_restore(object_settings::kTypeHarmonogram, inst.pool_index, fields, 2, 1,
                                      inst.was_updated);
    return;
  }
  auto *old = static_cast<char *>(object_table::allocate_zeroed(sizeof inst.data, "scheduler_hex"));
  std::uint8_t old_state = 0;
  const bool from_old = old != nullptr && legacy_values(inst, old, old_state);
  const bool stored = object_settings::store_or_restore(object_settings::kTypeHarmonogram, inst.pool_index, fields, 2,
                                                        1, inst.was_updated);
  if (stored && from_old)
  {
    std::memcpy(inst.data, old, sizeof inst.data);
    inst.state = old_state;
    object_settings::store_or_restore(object_settings::kTypeHarmonogram, inst.pool_index, fields, 2, 1,
                                      inst.was_updated);
  }
  object_table::release(old);
}

// set_state (N:119782): only a change acts: change vector, state, persistence, then OnStop / OnStart.
void set_state(lua_State *state, Instance &inst, std::uint8_t next)
{
  if (inst.state == next)
  {
    return;
  }
  emit(state, inst, kEvChange);
  inst.state = next;
  save_or_restore(inst);
  emit(state, inst, next == kStopped ? kEvStop : kEvStart);
}

// set_new_filed_value (N:119844): VALUE takes the raw value of position `pos`, OnHarmonogram, change vector.
void set_value(lua_State *state, Instance &inst, int pos)
{
  // localtime gives 0..671; anything else would index outside the week.
  if (pos < 0 || pos >= static_cast<int>(kSlots))
  {
    return;
  }
  inst.value = inst.rule.slots[pos];
  emit(state, inst, kEvHarmonogram);
  emit(state, inst, kEvChange);
}

// Init (img 0xa30d4): RUNNING without an event, CURPOS one before the current position, timer armed.
void init_instance(lua_State *state, Instance &inst)
{
  inst.state = kRunning;
  inst.curpos = now_position(state) - 1;
  inst.timer_ticks = kTimerTicks;
}

// Takes the next pool index for a new instance; nullptr when the pool is full or there is no memory.
Instance *create_instance(lua_State *state, int slot)
{
  if (s_pool_used >= kPoolSize)
  {
    return nullptr;
  }
  Instance *inst = s_instances.find_or_create(static_cast<int>(s_pool_used));
  if (inst == nullptr)
  {
    return nullptr;
  }
  inst->pool_index = static_cast<std::uint8_t>(s_pool_used);
  inst->slot = static_cast<std::int16_t>(slot);
  s_pool_used += 1;
  init_instance(state, *inst);
  return inst;
}

// Standalone instance of Vm slot `slot`, or nullptr.
Instance *find_by_slot(int slot)
{
  for (std::size_t i = 0; i < s_instances.count(); ++i)
  {
    Instance *inst = s_instances.at(i);
    if (inst->slot == slot && slot >= 0)
    {
      return inst;
    }
  }
  return nullptr;
}

// Instance of the object in argument 1 (self), or nullptr.
Instance *self_instance(lua_State *state)
{
  return find_by_slot(grenton::runtime::self_slot(state));
}

// Data set (lHarmonogramClass_Data): length check, copy, persistence, change vector, parse, value, start.
int data_set(lua_State *state, Instance &inst)
{
  const char *text = luaL_checklstring(state, kArg, nullptr);
  if (std::strlen(text) != kDataLen)
  {
    set_state(state, inst, kStopped);
    lua_pushinteger(state, kCodeLength);
    return 1;
  }
  // The first-update flag is read before the copy; the restore below may replace the text and the state.
  const bool first_update = !inst.was_updated;
  std::memcpy(inst.data, text, kDataLen);
  inst.data[kDataLen] = '\0';
  save_or_restore(inst);
  emit(state, inst, kEvChange);
  const int code = parse_rule(inst.data, inst.rule);
  if (code != 0)
  {
    set_state(state, inst, kStopped);
    lua_pushinteger(state, code);
    return 1;
  }
  // CURPOS is not updated, so the next 10 s tick fires OnHarmonogram again (start_at_first_rule is never set,
  // hypothesis H-4).
  set_value(state, inst, now_position(state));
  if (!first_update && inst.state == kStopped)
  {
    set_state(state, inst, kRunning);
  }
  lua_pushnil(state);
  return 1;
}

// The 10 s timer (img 0xa31c8): while RUNNING a new position sets the value.
void on_timer(lua_State *state, Instance &inst)
{
  if (inst.state != kRunning)
  {
    return;
  }
  const int pos = now_position(state);
  if (pos != inst.curpos)
  {
    inst.curpos = pos;
    set_value(state, inst, pos);
  }
}

// Getter of class 16: Data text, State, Value (nil while STOPPED), Min, Max; -1 for other indexes.
int push_results(lua_State *state, int index)
{
  Instance *inst = self_instance(state);
  if (inst == nullptr)
  {
    return -1;
  }
  switch (index)
  {
  case kFeatData:
    return data_access(state, *inst, false);
  case kFeatState:
    lua_pushinteger(state, inst->state);
    return 1;
  case kFeatValue:
    if (inst->state == kRunning)
    {
      lua_pushnumber(state, static_cast<lua_Number>(current_value(*inst)));
    }
    else
    {
      lua_pushnil(state);
    }
    return 1;
  case kFeatMin:
  case kFeatMax:
    return limit_access(state, *inst, false, index == kFeatMax);
  default:
    return -1;
  }
}

// Setter of class 16: Data (nil or a code), State and Value ignored (nil), Min, Max; -1 for other indexes.
int write_results(lua_State *state, int index)
{
  Instance *inst = self_instance(state);
  if (inst == nullptr)
  {
    return -1;
  }
  switch (index)
  {
  case kFeatData:
    return data_access(state, *inst, true);
  case kFeatState:
  case kFeatValue:
    lua_pushnil(state);
    return 1;
  case kFeatMin:
  case kFeatMax:
    return limit_access(state, *inst, true, index == kFeatMax);
  default:
    return -1;
  }
}

// execute: Start (0) and Stop (1) change the state; every method returns nil.
int execute_method(lua_State *state)
{
  const int method = static_cast<int>(luaL_checkinteger(state, 2));
  Instance *inst = self_instance(state);
  if (inst != nullptr && method == kMethodStart)
  {
    set_state(state, *inst, kRunning);
  }
  else if (inst != nullptr && method == kMethodStop)
  {
    set_state(state, *inst, kStopped);
  }
  lua_pushnil(state);
  return 1;
}

// Pool check of OBJECT:new(16, ...): nil when the 64 Schedulers (with hidden ones) exist.
bool reserve(lua_State *)
{
  return s_pool_used < kPoolSize;
}

// construct: the instance of the new object with the next pool index and Init.
void construct(lua_State *state, int slot)
{
  create_instance(state, slot);
}

// Plugin tick (100 ms): every instance counts its 10 s timer down, in pool order.
void tick(lua_State *state)
{
  for (std::size_t i = 0; i < s_instances.count(); ++i)
  {
    Instance &inst = *s_instances.at(i);
    inst.timer_ticks = static_cast<std::uint8_t>(inst.timer_ticks - 1);
    if (inst.timer_ticks == 0)
    {
      inst.timer_ticks = kTimerTicks;
      on_timer(state, inst);
    }
  }
}

} // namespace

// Frees the instances of the old script (their records stay in the SETTINGS.USR list).
void reset()
{
  s_instances.clear();
  s_pool_used = 0;
}

// Hidden Scheduler of a Thermostat.
Instance *create_hidden(lua_State *state, NotifyFn notify, void *owner)
{
  Instance *inst = create_instance(state, -1);
  if (inst != nullptr)
  {
    inst->notify = notify;
    inst->owner = owner;
  }
  return inst;
}

// Data get / set.
int data_access(lua_State *state, Instance &inst, bool set)
{
  if (set)
  {
    return data_set(state, inst);
  }
  lua_pushstring(state, inst.data);
  return 1;
}

// Min / Max get / set (lHarmonogramClass_Min / _Max).
int limit_access(lua_State *state, Instance &inst, bool set, bool max)
{
  float &limit = max ? inst.max : inst.min;
  if (!set)
  {
    lua_pushnumber(state, static_cast<lua_Number>(limit));
    return 1;
  }
  limit = static_cast<float>(luaL_checknumber(state, kArg));
  emit(state, inst, kEvChange);
  lua_pushnil(state);
  return 1;
}

// Value of the current raw slot value.
float current_value(const Instance &inst)
{
  return rule_value(inst.value, inst.rule);
}

// Registers class 16 with its tick and reset (the record goes through settings_usr).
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

} // namespace clu_objects::scheduler
