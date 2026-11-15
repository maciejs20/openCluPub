#pragma once

// Purpose: the rule list of the EventScheduler (class 43 = lAlarmClockClass) of CLU 5.15.24 without Lua and without
// persistence (AlarmClock_* N:60380-61460; 5.13.02 source dump:144555-146620): up to 16 CRON rules of at most 23
// characters, each allocated when it is added (object_table block, PSRAM on the board), with the CLU rules for a new
// rule, the smallest free id, the match of the first enabled rule, the list ordered by the parsed masks, the rule
// text and the minute-by-minute search of the next rule.  The plugin (event_scheduler.cpp) adds the Lua side and the
// SETTINGS.USR records.  Grenton task only (and native tests).

#include <cstddef>
#include <cstdint>
#include <ctime>

namespace clu_objects::event_scheduler
{

// ALARMCLOCK_RECORD_CNT_MAX and ALARMCLOCK_INPUT_RECORD_MAX_LENGTH.
inline constexpr std::uint16_t kMaxRules = 16;
inline constexpr std::size_t kRuleMax = 23;
// ALARMCLOCK_LIST_MAX_STR_LENGTH: buffer of the list and of one record text.
inline constexpr std::size_t kTextCap = 600;
// ALARMCLOCK_STRING_UNAVAILABLE.
inline constexpr const char *kUnavailable = "N/A";

// One rule (AlarmClockParameter).
struct Rule
{
  Rule *next = nullptr;
  std::uint16_t id = 0;
  std::uint8_t enabled = 1;
  char text[kRuleMax + 1] = {};
};

// The rules of one EventScheduler in list order (insertion / restore order).
class AlarmList
{
public:
  AlarmList() = default;
  AlarmList(const AlarmList &) = delete;
  AlarmList &operator=(const AlarmList &) = delete;
  // Frees every rule.
  ~AlarmList();

  // AlarmClock_AddAlarmRecord: a rule that passes the new-rule checks gets the smallest free id and enabled 1;
  // 0 when refused (full, empty, longer than 23, not a CRON rule, the same masks as a rule in the list, no memory).
  std::uint16_t add(const char *text);
  // AlarmClock_AddRecordList (restore): the same checks with the stored id and enabled flag; 0 when refused or the id
  // is already in the list.
  std::uint16_t add_with_id(const char *text, std::uint16_t id, std::uint8_t enabled);
  // Removes the rule `id`; false when there is none.
  bool remove(std::uint16_t id);
  // Removes the first rule; false when the list is empty.
  bool remove_first();
  // Rule `id`, or nullptr.
  Rule *find(std::uint16_t id) const;
  // Number of rules.
  std::uint16_t count() const { return count_; }
  // First rule (list order), nullptr when empty.
  const Rule *first() const { return head_; }

  // AlarmClock_CompareCroneDataAndSystime: id of the first enabled rule matching `tm`, 0 when none (or `running`
  // is false).
  std::uint16_t match(const std::tm &tm, bool running) const;
  // AlarmClock_GetAlarmRecord: `{id, enabled, "rule"}` of rule `id` or "N/A" in `out` (`cap` bytes).
  void record_text(std::uint16_t id, char *out, std::size_t cap) const;
  // AlarmClock_ListAlarmRecords: "N/A" when empty; otherwise "{" + the records ordered by the masks (hours,
  // minutes, dow, dom, months, flags) joined by "," + "}"; "" when the text would not fit `cap`.
  void list_text(char *out, std::size_t cap) const;
  // AlarmClock_GetNextAlarmRecord search: from `tm` the next minute up to 10079 times (minute, hour and weekday
  // move; the day of the month and the month stay) – the id of the first match, 0 when none.
  std::uint16_t next_match(std::tm tm) const;

private:
  // _CheckNewRecord: length of an acceptable new rule, 0 when refused.
  std::size_t check_new(const char *text) const;
  // _GetEmptyID: the smallest id 1..count not used, else count + 1.
  std::uint16_t empty_id() const;
  // Appends a new rule; nullptr without memory.
  Rule *append(const char *text, std::size_t len, std::uint16_t id, std::uint8_t enabled);

  Rule *head_ = nullptr;
  std::uint16_t count_ = 0;
};

} // namespace clu_objects::event_scheduler
