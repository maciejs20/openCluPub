// Purpose: EventScheduler (class 43) plugin (see event_scheduler.h): the Lua side of the rule list of alarm_list.cpp,
// the SETTINGS.USR records of the rules (save_object_data / get_object_data / del_object_data of the CLU storage
// driver) and the 1000 ms object timer.

// <climits> before lua.hpp: ESP limits.h lacks LLONG_MAX needed by Lua 5.3.
#include <climits>

#include "event_scheduler/event_scheduler.h"

#include "event_scheduler/alarm_list.h"

#include "class_catalog.h"
#include "clu/clu.h"
#include "object_settings/settings_usr.h"
#include "object_table.h"
#include "object_timer.h"
#include "xml_tables.h"

#include "lua.hpp"

#include <cstdint>
#include <cstring>
#include <ctime>
#include <new>

namespace clu_objects::event_scheduler
{
namespace
{

using grenton::gen::object_event_scheduler_v1::kClassId;
using grenton::gen::object_event_scheduler_v1::kFeatures;
using grenton::gen::object_event_scheduler_v1::kFeaturesCount;
using grenton::gen::object_event_scheduler_v1::kName;

// Events (XML; L_ALARMCLOCK_EVENT_VECTOR_*).
constexpr int kEvStart = 0;
constexpr int kEvStop = 1;
constexpr int kEvAlarm = 2;
constexpr int kEvRuleAdd = 3;
constexpr int kEvRuleDelete = 4;
// Features (img 0x1f9c0) and methods (img 0x1f994).
constexpr int kFeatList = 0;
constexpr int kFeatCurrent = 1;
constexpr int kFeatNext = 2;
constexpr int kFeatCount = 3;
constexpr int kFeatAvailable = 4;
constexpr int kFeatState = 5;
constexpr int kMethodStart = 0;
constexpr int kMethodStop = 1;
constexpr int kMethodAdd = 2;
constexpr int kMethodDelete = 3;
constexpr int kMethodGet = 4;
constexpr int kMethodEnable = 5;
constexpr int kMethodDisable = 6;
constexpr int kMethodList = 7;
constexpr int kMethodNext = 8;
constexpr int kMethodDeleteAll = 9;
// Object timer of init: every 1000 ms.
constexpr std::uint32_t kTimerPeriodMs = 1000;
// Argument of a method or a set.
constexpr int kArg = 3;
// struct settings_event_scheduler_info in the record data (after the 16-byte hash, store_event_scheduler_info
// dump:367300): records at +16 (4), record at +20 (1), id at +22 (2), str_data[300] at +24, state at +324 (1); the
// hash covers records, record, id and str_data (hash_l_set_event_scheduler_info dump:367076).
constexpr std::uint16_t kOffRecords = 16;
constexpr std::uint16_t kOffRecord = 20;
constexpr std::uint16_t kOffId = 22;
constexpr std::uint16_t kOffText = 24;
constexpr std::uint16_t kOffState = 324;
constexpr std::size_t kInfoTextCap = 300;
constexpr int kInfoFields = 5;
constexpr int kInfoHashed = 4;
// Block name of the temporary record buffer.
constexpr const char *kInfoBlock = "event_info";

// settings_event_scheduler_info of the CLU (one record of the store or restore).
struct Info
{
  std::uint32_t records = 0;
  std::uint8_t record = 0;
  std::uint16_t id = 0;
  char text[kInfoTextCap] = {};
  std::uint8_t state = 0;
};

// One EventScheduler object of the running script (AlarmClock_t).
struct Scheduler
{
  AlarmList rules;
  grenton::runtime::ObjectTimer timer;
  std::int16_t slot = -1;
  std::uint8_t pool_index = 0;
  std::uint8_t state = 0;
  std::uint8_t last_minute = 0;
  std::uint16_t next_rule_id = 0;
  bool next_needs_update = true;
  // first_update of the CLU object (was_updated_at_least_one of l_module_store_or_restore_data).
  bool was_updated = false;
};

// Objects keyed by Vm slot, in creation (pool) order; freed on reload.
object_table::ObjectTable<Scheduler> s_items{"event_scheduler", kPoolSize};

// Fields of `info` for the settings store.
void info_fields(Info &info, object_settings::Field (&f)[kInfoFields])
{
  f[0] = {&info.records, kOffRecords, sizeof info.records};
  f[1] = {&info.record, kOffRecord, sizeof info.record};
  f[2] = {&info.id, kOffId, sizeof info.id};
  f[3] = {info.text, kOffText, sizeof info.text};
  f[4] = {&info.state, kOffState, sizeof info.state};
}

// Record key of sub-record `record` (obj_id = (id << 16) | subid).
std::uint32_t record_key(const Scheduler &s, std::uint32_t record)
{
  return (static_cast<std::uint32_t>(s.pool_index) << 16) | (record & 0xffffu);
}

// A zeroed Info for one operation (PSRAM on the board, freed after it); nullptr without memory.
Info *new_info()
{
  void *block = object_table::allocate_block(sizeof(Info), kInfoBlock);
  return block != nullptr ? new (block) Info() : nullptr;
}

// Gives the Info of new_info() back.
void free_info(Info *info)
{
  object_table::release_block(info, sizeof(Info), kInfoBlock);
}

// save_object_data: l_module_store_or_restore_event_scheduler of `info` under its record number.
void save(Scheduler &s, Info &info)
{
  object_settings::Field f[kInfoFields];
  info_fields(info, f);
  object_settings::store_or_restore(object_settings::kTypeEventScheduler, record_key(s, info.record), f, kInfoFields,
                                    kInfoHashed, s.was_updated);
}

// Stores the count record (sub-record 0) with `count` rules.
void save_count(Scheduler &s, std::uint32_t count)
{
  Info *info = new_info();
  if (info == nullptr)
  {
    return;
  }
  info->records = count;
  save(s, *info);
  free_info(info);
}

// Stores rule `r` as sub-record `index`.
void save_rule(Scheduler &s, std::uint8_t index, const Rule &r)
{
  Info *info = new_info();
  if (info == nullptr)
  {
    return;
  }
  info->record = index;
  info->id = r.id;
  std::strncpy(info->text, r.text, sizeof info->text - 1);
  info->state = r.enabled;
  save(s, *info);
  free_info(info);
}

// reload_data: the count record and every rule rewritten in list order.
void reload_data(Scheduler &s)
{
  save_count(s, s.rules.count());
  std::uint8_t index = 1;
  for (const Rule *r = s.rules.first(); r != nullptr; r = r->next)
  {
    save_rule(s, index, *r);
    index = static_cast<std::uint8_t>(index + 1);
  }
}

// AlarmClock_Construct restore: the count record, then every sub-record through AddRecordList (a missing one keeps
// the previous values in the buffer, like the CLU's single obj_info).
void restore(Scheduler &s)
{
  Info *info = new_info();
  if (info == nullptr)
  {
    return;
  }
  object_settings::Field f[kInfoFields];
  info_fields(*info, f);
  object_settings::restore_only(object_settings::kTypeEventScheduler, record_key(s, 0), f, kInfoFields);
  const auto records = static_cast<std::uint8_t>(info->records);
  for (std::uint8_t i = 1; i <= records && i != 0; ++i)
  {
    info->record = i;
    info->records = 0;
    object_settings::restore_only(object_settings::kTypeEventScheduler, record_key(s, i), f, kInfoFields);
    info->text[sizeof info->text - 1] = '\0';
    s.rules.add_with_id(info->text, info->id, info->state);
  }
  free_info(info);
}

// AlarmClock_SetState: the state and a new next-rule search.
void set_state(Scheduler &s, std::uint8_t state)
{
  s.state = state;
  s.next_needs_update = true;
  s.next_rule_id = 0;
}

// _get_systime: local time of the CLU RTC (1970 without a clock hook).
std::tm local_now(lua_State *state)
{
  std::tm tm{};
  if (!clu::rtc_local_time(state, tm))
  {
    const std::time_t zero = 0;
    gmtime_r(&zero, &tm);
  }
  return tm;
}

// Scheduler of the object in argument 1, or nullptr.
Scheduler *self_scheduler(lua_State *state)
{
  const int slot = grenton::runtime::self_slot(state);
  return slot < 0 ? nullptr : s_items.find(slot);
}

// Pushes a text built in a temporary 600-byte block (the CLU stack buffer); "" without memory.
template <typename Build> void push_text(lua_State *state, Build build)
{
  void *block = object_table::allocate_block(kTextCap, kInfoBlock);
  if (block == nullptr)
  {
    lua_pushstring(state, "");
    return;
  }
  auto *text = static_cast<char *>(block);
  build(text);
  lua_pushstring(state, text);
  object_table::release_block(block, kTextCap, kInfoBlock);
}

// AlarmClock_GetNextAlarmRecord: a new search when needed and not STOPPED, then the record of the cached id.
void push_next(lua_State *state, Scheduler &s)
{
  if (s.next_needs_update && s.state != 0)
  {
    s.next_rule_id = s.rules.next_match(local_now(state));
    s.next_needs_update = false;
  }
  push_text(state, [&](char *t) { s.rules.record_text(s.next_rule_id, t, kTextCap); });
}

// AlarmClock_AddAlarmRecord with its two records (count, new rule) and OnRuleAdd for an id.
void add_rule(lua_State *state, Scheduler &s)
{
  const char *text = luaL_checklstring(state, kArg, nullptr);
  const std::uint16_t id = s.rules.add(text);
  if (id != 0)
  {
    s.next_needs_update = true;
    save_count(s, s.rules.count());
    save_rule(s, static_cast<std::uint8_t>(s.rules.count()), *s.rules.find(id));
  }
  lua_pushinteger(state, id);
  if (id != 0)
  {
    grenton::runtime::raise_event(state, s.slot, kEvRuleAdd);
  }
}

// AlarmClock_DeleteAlarmRecord: 0 and OnRuleDelete when removed (the last sub-record dropped, the rest rewritten),
// 1 for an empty list, id 0 or an unknown id.
void delete_rule(lua_State *state, Scheduler &s)
{
  const auto id = static_cast<std::uint16_t>(static_cast<std::int16_t>(luaL_checkinteger(state, kArg)));
  const std::uint16_t before = s.rules.count();
  const bool removed = before != 0 && id != 0 && s.rules.remove(id);
  if (removed)
  {
    object_settings::remove_record(object_settings::kTypeEventScheduler, record_key(s, before));
    s.next_needs_update = true;
    reload_data(s);
  }
  lua_pushinteger(state, removed ? 0 : 1);
  if (removed)
  {
    grenton::runtime::raise_event(state, s.slot, kEvRuleDelete);
  }
}

// AlarmClock_DeleteAllAlarmRecords: every rule and its last sub-record dropped one by one, then the count record;
// 0 and OnRuleDelete when the list was not empty, 1 otherwise.
void delete_all(lua_State *state, Scheduler &s)
{
  const bool had = s.rules.count() != 0;
  while (s.rules.count() != 0)
  {
    const std::uint16_t cnt = s.rules.count();
    s.rules.remove_first();
    object_settings::remove_record(object_settings::kTypeEventScheduler, record_key(s, cnt));
  }
  if (had)
  {
    reload_data(s);
    s.next_needs_update = true;
  }
  lua_pushinteger(state, had ? 0 : 1);
  if (had)
  {
    grenton::runtime::raise_event(state, s.slot, kEvRuleDelete);
  }
}

// AlarmClock_EnableRule / DisableRule: 0 and every record rewritten when found, 1 otherwise.
void enable_rule(lua_State *state, Scheduler &s, std::uint8_t enabled)
{
  Rule *r = s.rules.find(static_cast<std::uint16_t>(luaL_checkinteger(state, kArg)));
  if (r != nullptr)
  {
    r->enabled = enabled;
    reload_data(s);
    s.next_needs_update = true;
  }
  lua_pushinteger(state, r != nullptr ? 0 : 1);
}

// Methods 0..4 (start, stop and the rule changes); false for the others.
bool execute_change(lua_State *state, Scheduler &s, lua_Integer method)
{
  switch (method)
  {
  case kMethodStart:
  case kMethodStop:
    set_state(s, method == kMethodStart ? 1 : 0);
    grenton::runtime::raise_event(state, s.slot, method == kMethodStart ? kEvStart : kEvStop);
    lua_pushnil(state);
    return true;
  case kMethodAdd:
    add_rule(state, s);
    return true;
  case kMethodDelete:
    delete_rule(state, s);
    return true;
  case kMethodDeleteAll:
    delete_all(state, s);
    return true;
  default:
    return false;
  }
}

// execute (img 0x1f994): the result of every method (nil for an index past the table).
int execute_method(lua_State *state)
{
  const lua_Integer method = luaL_checkinteger(state, 2);
  Scheduler *s = self_scheduler(state);
  if (s == nullptr || execute_change(state, *s, method))
  {
    if (s == nullptr)
    {
      lua_pushnil(state);
    }
    return 1;
  }
  switch (method)
  {
  case kMethodGet:
  {
    const auto id = static_cast<std::uint16_t>(luaL_checkinteger(state, kArg));
    push_text(state, [&](char *t) { s->rules.record_text(id, t, kTextCap); });
    break;
  }
  case kMethodEnable:
  case kMethodDisable:
    enable_rule(state, *s, method == kMethodEnable ? 1 : 0);
    break;
  case kMethodList:
    push_text(state, [&](char *t) { s->rules.list_text(t, kTextCap); });
    break;
  case kMethodNext:
    push_next(state, *s);
    break;
  default:
    lua_pushnil(state);
    break;
  }
  return 1;
}

// Getter of class 43 (img 0x1f9c0); -1 past the table.
int push_results(lua_State *state, int index)
{
  Scheduler *s = self_scheduler(state);
  if (s == nullptr)
  {
    return -1;
  }
  switch (index)
  {
  case kFeatList:
    push_text(state, [&](char *t) { s->rules.list_text(t, kTextCap); });
    return 1;
  case kFeatCurrent:
  {
    const std::uint16_t id = s->rules.match(local_now(state), s->state == 1);
    push_text(state, [&](char *t) { s->rules.record_text(id, t, kTextCap); });
    return 1;
  }
  case kFeatNext:
    push_next(state, *s);
    return 1;
  case kFeatCount:
    lua_pushinteger(state, s->rules.count());
    return 1;
  case kFeatAvailable:
    lua_pushinteger(state, kMaxRules - s->rules.count());
    return 1;
  case kFeatState:
    lua_pushinteger(state, s->state != 0 ? 1 : 0);
    return 1;
  default:
    return -1;
  }
}

// Setter of class 43: State (a non-zero integer starts with OnStart, 0 does nothing); the others answer nil.
int write_results(lua_State *state, int index)
{
  Scheduler *s = self_scheduler(state);
  if (s == nullptr || index < kFeatList || index > kFeatState)
  {
    return -1;
  }
  if (index == kFeatState && luaL_checkinteger(state, kArg) != 0)
  {
    set_state(*s, 1);
    grenton::runtime::raise_event(state, s->slot, kEvStart);
  }
  lua_pushnil(state);
  return 1;
}

// on_timer: once per new tm_min of the local CLU time the next-rule search is renewed and a matching enabled rule
// raises OnEvent.
void on_timer(lua_State *state, Scheduler &s)
{
  const std::tm tm = local_now(state);
  if (static_cast<std::uint8_t>(tm.tm_min) == s.last_minute)
  {
    return;
  }
  s.next_needs_update = true;
  s.last_minute = static_cast<std::uint8_t>(tm.tm_min);
  if (s.rules.match(tm, s.state == 1) != 0)
  {
    grenton::runtime::raise_event(state, s.slot, kEvAlarm);
  }
}

// Pool check of OBJECT:new(43, ...): nil when 64 objects exist.
bool reserve(lua_State *)
{
  return s_items.count() < kPoolSize;
}

// construct: AlarmClock_Construct (STOPPED, the rules restored) and the 1000 ms timer.
void construct(lua_State *, int slot)
{
  const std::size_t pool = s_items.count();
  Scheduler *s = s_items.find_or_create(slot);
  if (s == nullptr)
  {
    return;
  }
  s->slot = static_cast<std::int16_t>(slot);
  s->pool_index = static_cast<std::uint8_t>(pool);
  restore(*s);
  s->timer.start(kTimerPeriodMs);
}

// Plugin tick (100 ms): the 1 s timers in creation order.
void tick(lua_State *state)
{
  for (std::size_t i = 0; i < s_items.count(); ++i)
  {
    Scheduler &s = *s_items.at(i);
    if (s.timer.step())
    {
      on_timer(state, s);
    }
  }
}

// Reset callback: the objects and their rules of the old script are freed (the records stay in SETTINGS.USR).
void reset()
{
  s_items.clear();
}

} // namespace

// Registers class 43, its tick and its reset.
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

} // namespace clu_objects::event_scheduler
