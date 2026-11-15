// Purpose: Calendar (class 15) plugin like CLU 5.15.24 (N:119470-119740; 5.13.02 source US:7043-7200): OBJECT:new in
// the pool of 64 (lCalendarClass_Create: the 65th is nil), the Rule / SinceLastRun / ToNextRun / State features, the
// methods Start / Stop / SetRule (2, not in the XML) / CancelNext with the internal change vector 4, the 1000 ms
// object timer that checks the CRON rule once per minute of the CLU RTC, and the persisted record of the Rule text
// and the state in a:\SETTINGS.USR (type CAL 0x0f, set_size 320: rule[300] at data +16 hashed, state at +316; keyed
// by the calendar pool index = creation order, hypothesis; save_or_restore_calendar_data, US:7043-7083).
// Grenton task only.

// <climits> before lua.hpp: ESP limits.h lacks LLONG_MAX needed by Lua 5.3.
#include <climits>

#include "lua.hpp"

#include "calendar.h"
#include "cron.h"

#include "class_catalog.h"
#include "clu/clu.h"
#include "object_table.h"
#include "object_timer.h"
#include "xml_tables.h"

#include "object_settings/object_settings.h"
#include "object_settings/settings_usr.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace clu_objects::calendar
{
namespace
{

using grenton::gen::object_calendar_v1::kClassId;
using grenton::gen::object_calendar_v1::kEvents;
using grenton::gen::object_calendar_v1::kEventsCount;
using grenton::gen::object_calendar_v1::kFeatures;
using grenton::gen::object_calendar_v1::kFeaturesCount;
using grenton::gen::object_calendar_v1::kMethods;
using grenton::gen::object_calendar_v1::kMethodsCount;
using grenton::gen::object_calendar_v1::kName;

constexpr std::size_t kMaxCalendars = 64;
constexpr std::size_t kNameCap = 32;
// sizeof(cal->rule) of VIRT_DEVICE_CRON_CALENDAR: the 300 bytes the CAL record keeps and hashes (FUN_000c5c54
// N:147750); set_new_rule accepts a rule shorter than 299 characters.
constexpr std::size_t kRuleCap = 300;
// Record offsets of the CAL type (struct l_set_calendar after the hash).
constexpr std::uint16_t kRecordRuleOffset = 16;
constexpr std::uint16_t kRecordStateOffset = 316;

// Finds the feature index by name in generated XML tables.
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

// Finds the execute method index by name in generated XML tables.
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

// Finds the event address by name in generated XML tables.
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

const int kRule = feature_index("Rule");
const int kSinceLastRun = feature_index("SinceLastRun");
const int kToNextRun = feature_index("ToNextRun");
const int kState = feature_index("State");

const int kStart = method_index("Start");
const int kStop = method_index("Stop");
const int kCancelNext = method_index("CancelNext");

const int kOnCalendar = event_address("OnCalendar");
const int kOnStart = event_address("OnStart");
const int kOnStop = event_address("OnStop");
const int kOnCancel = event_address("OnCancel");
// Internal change vector L_CALENDAR_EVENT_VECTOR_CR (not in the XML; a script may still add a handler to it).
constexpr int kEvChange = 4;
// Method 2 method_set_rule of lCalendarClass_Methods (dump:31518-31521; not in the XML).
constexpr int kSetRule = 2;
// Object timer of Init: every 1000 ms (lua_timer_every_ms, 5.15.24 Init img 0xa29ac).
constexpr std::uint32_t kTimerPeriodMs = 1000;

// Checks whether all XML indices are resolved.
bool indexes_ready()
{
  return kRule >= 0 && kSinceLastRun >= 0 && kToNextRun >= 0 && kState >= 0 && kStart >= 0 && kStop >= 0 &&
         kCancelNext >= 0 && kOnCalendar >= 0 && kOnStart >= 0 && kOnStop >= 0 && kOnCancel >= 0;
}

// One calendar of the running script.
struct CalendarSlot
{
  bool used = false;
  int slot = -1;
  char name[kNameCap] = {};
  // Rule text like cal->rule: copied with strcpy, so bytes after the terminator stay from a longer earlier rule.
  char rule[kRuleCap] = {};
  CronRule cron{};
  bool rule_valid = false;
  std::uint8_t state = 1; // 1 = Running (default upon creation per manual and original firmware), 0 = Stopped
  // Creation order among the calendars of the script (get_id, the record id).
  std::uint8_t pool_index = 0;
  // was_updated_at_least_one of the CLU (first-update rule of the record).
  bool was_updated = false;
  // LASTRUN: RTC seconds of the last OnCalendar, 0 = never.
  std::uint32_t last_run = 0;
  int ignore_next = 0;
  // LAST_CRON_CHECK: tm_min of the last timer step that changed it (item field, starts at 0).
  std::uint8_t last_min = 0;
  grenton::runtime::ObjectTimer timer;
};

// Calendars of the loaded script: one block per object created by OBJECT:new, freed on reload.
object_table::ObjectTable<CalendarSlot> s_slots{"calendar", kMaxCalendars};

// Returns the calendar of object slot `slot`, creating it on the first call; nullptr when the table is
// full or there is no memory.
CalendarSlot *find_or_alloc_slot(int slot)
{
  CalendarSlot *cal = s_slots.find_or_create(slot);
  if (cal != nullptr && !cal->used)
  {
    cal->used = true;
    cal->slot = slot;
  }
  return cal;
}

// Finds an existing calendar by object slot number; nullptr when that object has no calendar.
CalendarSlot *find_slot(int slot)
{
  return s_slots.find(slot);
}

// Called after OBJECT:new(15, ...). Seeds default State=1 (lCalendarClass_Create: RUNNING), the pool index, the object
// symbol name and the 1000 ms timer.
void construct(lua_State *state, int slot)
{
  CalendarSlot *cal = find_or_alloc_slot(slot);
  if (cal == nullptr)
  {
    return;
  }
  cal->state = 1;
  std::memset(cal->rule, 0, sizeof cal->rule);
  cal->rule_valid = false;
  cal->last_run = 0;
  cal->ignore_next = 0;
  cal->last_min = 0;
  cal->timer.start(kTimerPeriodMs);
  cal->was_updated = false;
  cal->pool_index = static_cast<std::uint8_t>(s_slots.count() - 1);
  const char *sym = grenton::runtime::slot_name(state, slot);
  if (sym != nullptr && sym[0] != '\0')
  {
    std::snprintf(cal->name, sizeof cal->name, "%s", sym);
  }
  grenton::runtime::write_int_feature(state, slot, kState, 1);
}

// Old (0.2.0-0.2.25) settings line of `cal` (keyed by the object symbol) when its FNV-1a hash equals the hash of the
// rule and state now (migration, NEW-13): the rule into `rule` and the state.
bool legacy_values(const CalendarSlot &cal, char *rule, std::uint8_t &obj_state)
{
  std::uint32_t hash = 0;
  int state_val = 0;
  if (cal.name[0] == '\0' || !object_settings::legacy_find(kClassId, cal.name, hash, state_val, rule, kRuleCap) ||
      hash != object_settings::compute_baseline_hash(cal.rule, cal.state))
  {
    return false;
  }
  obj_state = state_val == 0 ? 0 : 1;
  return true;
}

// save_or_restore_calendar_data: the CAL record of the calendar (first-update rule, later stores); an old settings
// line found at the first update follows as a later store (migration).
void save_or_restore(CalendarSlot &cal)
{
  object_settings::Field fields[2] = {
      {cal.rule, kRecordRuleOffset, sizeof cal.rule},
      {&cal.state, kRecordStateOffset, sizeof cal.state},
  };
  char old_rule[kRuleCap] = {};
  std::uint8_t old_state = 0;
  const bool from_old = !cal.was_updated && object_settings::legacy_active() && legacy_values(cal, old_rule, old_state);
  const bool stored =
      object_settings::store_or_restore(object_settings::kTypeCalendar, cal.pool_index, fields, 2, 1, cal.was_updated);
  if (stored && from_old)
  {
    std::memset(cal.rule, 0, sizeof cal.rule);
    std::snprintf(cal.rule, sizeof cal.rule, "%s", old_rule);
    cal.state = old_state;
    object_settings::store_or_restore(object_settings::kTypeCalendar, cal.pool_index, fields, 2, 1, cal.was_updated);
  }
}

// set_state: only a change acts (state, State feature, record).
void set_state(lua_State *state, int slot, CalendarSlot &cal, std::uint8_t next)
{
  if (cal.state == next)
  {
    return;
  }
  cal.state = next;
  grenton::runtime::write_int_feature(state, slot, kState, next);
  save_or_restore(cal);
}

// set_new_rule (US:7052-7071, 5.15.24 ann:128746): a rule shorter than 299 characters is parsed straight into the
// live CRON.  A failed parse leaves what the parser wrote there (masks cleared, then the fields before the error and
// the committed elements of the failing one, parse_cron), so the calendar keeps running on that partial rule: no
// change vector, the rule text and the state stay as they were.  On success the change vector, the copy, the record
// (a restored rule that differs is parsed again).  true when the rule in use parses.
bool set_new_rule(lua_State *state, int slot, CalendarSlot &cal, const char *rule)
{
  const std::size_t len = std::strlen(rule);
  if (len >= sizeof cal.rule - 1 || !parse_cron(rule, cal.cron))
  {
    return false;
  }
  grenton::runtime::raise_event(state, slot, kEvChange);
  // strcpy: the bytes after the terminator keep what a longer earlier rule left there.
  std::memcpy(cal.rule, rule, len + 1);
  cal.rule_valid = true;
  save_or_restore(cal);
  grenton::runtime::write_int_feature(state, slot, kState, cal.state);
  if (std::strcmp(rule, cal.rule) != 0)
  {
    cal.rule_valid = parse_cron(cal.rule, cal.cron);
  }
  return cal.rule_valid;
}

// Intercepts feature write (Rule) like prop_rule (US:7096-7114): a rule that set_new_rule refuses stops the calendar
// (State 0, OnStop, change vector) and its rule reads "ERROR".  Answers nil either way.
bool write_feature(lua_State *state, int index)
{
  if (index != kRule)
  {
    return false;
  }
  const int slot = grenton::runtime::self_slot(state);
  CalendarSlot *cal = find_slot(slot);
  if (cal == nullptr)
  {
    return false;
  }
  const char *rule_str = luaL_checkstring(state, 3);
  if (set_new_rule(state, slot, *cal, rule_str))
  {
    return true;
  }
  set_state(state, slot, *cal, 0);
  grenton::runtime::raise_event(state, slot, kOnStop);
  grenton::runtime::raise_event(state, slot, kEvChange);
  std::memcpy(cal->rule, "ERROR", sizeof "ERROR");
  cal->rule_valid = false;
  return true;
}

// Pushes live feature values to Lua stack (Rule, SinceLastRun, ToNextRun, State).
bool push_feature(lua_State *state, int index)
{
  const int slot = grenton::runtime::self_slot(state);
  CalendarSlot *cal = find_slot(slot);
  if (cal == nullptr)
  {
    return false;
  }

  if (index == kRule)
  {
    lua_pushstring(state, cal->rule);
    return true;
  }
  if (index == kSinceLastRun)
  {
    // prop_since_last_run: unsigned minutes since LASTRUN (a clock moved back gives a large number), -1 never run.
    std::uint32_t now = 0;
    clu::rtc_seconds(state, now);
    const lua_Integer value = cal->last_run == 0 ? -1 : static_cast<lua_Integer>((now - cal->last_run) / 60u);
    lua_pushinteger(state, value);
    return true;
  }
  if (index == kToNextRun)
  {
    // prop_to_next_run: -1 while stopped; otherwise next_cron_execution of the masks in use (-1 for an empty
    // field) skipping the cancelled runs, from the local time of the CLU RTC.
    std::tm tm{};
    const bool clock = clu::rtc_local_time(state, tm);
    lua_pushinteger(state, cal->state == 0 || !clock ? -1 : next_cron_run_minutes(cal->cron, tm, cal->ignore_next));
    return true;
  }
  if (index == kState)
  {
    lua_pushinteger(state, cal->state);
    return true;
  }
  return false;
}

// Executes Calendar methods: Start (0), Stop (1), SetRule (2: boolean result) and CancelNext (3); every method raises
// its event and the change vector like method_start / method_stop / method_cancel_next (US:7140-7170).
int execute(lua_State *state)
{
  const int method = static_cast<int>(luaL_checkinteger(state, 2));
  const int slot = grenton::runtime::self_slot(state);
  CalendarSlot *cal = find_slot(slot);
  if (cal == nullptr)
  {
    lua_pushnil(state);
    return 1;
  }
  if (method == kSetRule)
  {
    // method_set_rule: only the parse result, no ERROR text and no stop on a refused rule.
    const char *rule = luaL_checklstring(state, 3, nullptr);
    lua_pushboolean(state, set_new_rule(state, slot, *cal, rule) ? 1 : 0);
    return 1;
  }
  if (method == kStart)
  {
    set_state(state, slot, *cal, 1);
    grenton::runtime::raise_event(state, slot, kOnStart);
    grenton::runtime::raise_event(state, slot, kEvChange);
  }
  else if (method == kStop)
  {
    set_state(state, slot, *cal, 0);
    grenton::runtime::raise_event(state, slot, kOnStop);
    grenton::runtime::raise_event(state, slot, kEvChange);
  }
  else if (method == kCancelNext)
  {
    // A negative count is clamped to 0 (A-35); the CLU casts it to uint32.
    const lua_Integer cnt = luaL_checkinteger(state, 3);
    cal->ignore_next = cnt > 0 ? static_cast<int>(cnt) : 0;
    grenton::runtime::raise_event(state, slot, kOnCancel);
    grenton::runtime::raise_event(state, slot, kEvChange);
  }
  lua_pushnil(state);
  return 1;
}

// on_timer of one calendar (US:7172-7199): a new tm_min of the local CLU time is stored; while RUNNING a matching
// rule raises OnCalendar and the change vector (LASTRUN = RTC seconds) or uses up one cancelled run.
void on_timer(lua_State *state, CalendarSlot &cal)
{
  std::tm tm{};
  std::uint32_t now = 0;
  if (!clu::rtc_local_time(state, tm) || !clu::rtc_seconds(state, now) ||
      static_cast<std::uint8_t>(tm.tm_min) == cal.last_min)
  {
    return;
  }
  cal.last_min = static_cast<std::uint8_t>(tm.tm_min);
  if (cal.state != 1 || !cron_matches(cal.cron, tm))
  {
    return;
  }
  if (cal.ignore_next == 0)
  {
    cal.last_run = now;
    grenton::runtime::raise_event(state, cal.slot, kOnCalendar);
    grenton::runtime::raise_event(state, cal.slot, kEvChange);
  }
  else
  {
    cal.ignore_next -= 1;
  }
}

// Plugin tick (100 ms): every calendar steps its 1000 ms timer, in creation order.
void tick(lua_State *state)
{
  for (std::size_t i = 0; i < s_slots.count(); ++i)
  {
    CalendarSlot &cal = *s_slots.at(i);
    if (cal.timer.step())
    {
      on_timer(state, cal);
    }
  }
}

// Pool check of OBJECT:new(15, ...): nil when 64 calendars exist (lCalendarClass_Create, N:119656).
bool reserve(lua_State *)
{
  return s_slots.count() < kMaxCalendars;
}

} // namespace

// Frees every calendar on new script load (their records stay in the SETTINGS.USR list).
void reset()
{
  s_slots.clear();
}

// Registers Calendar plugin in runtime class catalog.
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
      .push = &push_feature,
      .execute = &execute,
      .construct = &construct,
      .reserve = &reserve,
  };
  return grenton::runtime::register_class(plugin) && grenton::runtime::register_tick(&tick) &&
         grenton::runtime::register_reset(&reset);
}

} // namespace clu_objects::calendar
