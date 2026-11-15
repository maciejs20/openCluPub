// Purpose: the rule list of the EventScheduler (see alarm_list.h), written from the behaviour of AlarmClock_* of
// CLU 5.15.24 (5.13.02 source dump:144555-146620).  The CRON parser and matcher are the Calendar ones (lua_crone_parse,
// lua_cron_can_schedule_job).

#include "event_scheduler/alarm_list.h"

#include "calendar/cron.h"
#include "object_table.h"

#include <cstdio>
#include <cstring>
#include <new>

namespace clu_objects::event_scheduler
{
namespace
{

// Block name of a rule on the memory page.
constexpr const char *kRuleBlock = "event_rule";
// Minutes of the next-rule search (7 * 24 * 60 - 1).
constexpr std::uint32_t kSearchMinutes = 7u * 24u * 60u - 1u;
// ALARMCLOCK_MYGRENTON_STR_FORMAT.
constexpr const char *kRecordFormat = "{%u, %u, \"%s\"}";
// Extra room of a list entry in the CLU length check (strlen(rule) + strlen(buffer) + 10).
constexpr std::size_t kListEntryRoom = 10;

using calendar::CronRule;

// AlarmClock_IfLower(start, rule): true when `rule` is lower than `start` in the order hours, minutes, dow, dom,
// months, flags.
bool is_lower(const CronRule &start, const CronRule &rule)
{
  if (rule.hours != start.hours)
  {
    return rule.hours < start.hours;
  }
  if (rule.minutes != start.minutes)
  {
    return rule.minutes < start.minutes;
  }
  if (rule.dow != start.dow)
  {
    return rule.dow < start.dow;
  }
  if (rule.dom != start.dom)
  {
    return rule.dom < start.dom;
  }
  if (rule.months != start.months)
  {
    return rule.months < start.months;
  }
  return rule.flags < start.flags;
}

// The masks are equal (the duplicate test of _new_record_is_correct).
bool same_masks(const CronRule &a, const CronRule &b)
{
  return a.minutes == b.minutes && a.hours == b.hours && a.dom == b.dom && a.months == b.months && a.dow == b.dow &&
         a.flags == b.flags;
}

// _increment_minute_time: minute, hour and weekday move; the day of the month and the month do not.
void next_minute(std::tm &tm)
{
  if (++tm.tm_min > 59)
  {
    tm.tm_min = 0;
    if (++tm.tm_hour > 23)
    {
      tm.tm_hour = 0;
      if (++tm.tm_wday > 6)
      {
        tm.tm_wday = 0;
      }
    }
  }
}

} // namespace

// Frees the rule blocks.
AlarmList::~AlarmList()
{
  while (remove_first())
  {
  }
}

// _CheckNewRecord with _new_record_is_correct.
std::size_t AlarmList::check_new(const char *text) const
{
  const std::size_t len = std::strlen(text);
  CronRule parsed{};
  if (count_ >= kMaxRules || len == 0 || len > kRuleMax || !calendar::parse_cron(text, parsed))
  {
    return 0;
  }
  for (const Rule *r = head_; r != nullptr; r = r->next)
  {
    CronRule other{};
    calendar::parse_cron(r->text, other);
    if (same_masks(other, parsed))
    {
      return 0;
    }
  }
  return len;
}

// _GetEmptyID.
std::uint16_t AlarmList::empty_id() const
{
  for (std::uint16_t id = 1; id <= count_; ++id)
  {
    if (find(id) == nullptr)
    {
      return id;
    }
  }
  return static_cast<std::uint16_t>(count_ + 1);
}

// Appends a rule block at the end of the list.
Rule *AlarmList::append(const char *text, std::size_t len, std::uint16_t id, std::uint8_t enabled)
{
  void *block = object_table::allocate_block(sizeof(Rule), kRuleBlock);
  if (block == nullptr)
  {
    return nullptr;
  }
  auto *rule = new (block) Rule();
  rule->id = id;
  rule->enabled = enabled;
  std::memcpy(rule->text, text, len);
  Rule **tail = &head_;
  while (*tail != nullptr)
  {
    tail = &(*tail)->next;
  }
  *tail = rule;
  count_ = static_cast<std::uint16_t>(count_ + 1);
  return rule;
}

// AlarmClock_AddAlarmRecord (enabled 1 on add).
std::uint16_t AlarmList::add(const char *text)
{
  const std::size_t len = check_new(text);
  if (len == 0)
  {
    return 0;
  }
  const Rule *rule = append(text, len, empty_id(), 1);
  return rule != nullptr ? rule->id : 0;
}

// AlarmClock_AddRecordList.
std::uint16_t AlarmList::add_with_id(const char *text, std::uint16_t id, std::uint8_t enabled)
{
  const std::size_t len = check_new(text);
  if (len == 0 || find(id) != nullptr)
  {
    return 0;
  }
  const Rule *rule = append(text, len, id, enabled);
  return rule != nullptr ? rule->id : 0;
}

// Unlinks and frees rule `id`.
bool AlarmList::remove(std::uint16_t id)
{
  Rule **link = &head_;
  while (*link != nullptr && (*link)->id != id)
  {
    link = &(*link)->next;
  }
  if (*link == nullptr)
  {
    return false;
  }
  Rule *gone = *link;
  *link = gone->next;
  gone->~Rule();
  object_table::release_block(gone, sizeof(Rule), kRuleBlock);
  count_ = static_cast<std::uint16_t>(count_ - 1);
  return true;
}

// Unlinks and frees the first rule.
bool AlarmList::remove_first()
{
  return head_ != nullptr && remove(head_->id);
}

// Rule of `id`.
Rule *AlarmList::find(std::uint16_t id) const
{
  for (Rule *r = head_; r != nullptr; r = r->next)
  {
    if (r->id == id)
    {
      return r;
    }
  }
  return nullptr;
}

// First enabled matching rule in list order.
std::uint16_t AlarmList::match(const std::tm &tm, bool running) const
{
  if (!running)
  {
    return 0;
  }
  for (const Rule *r = head_; r != nullptr; r = r->next)
  {
    CronRule cron{};
    if (r->enabled != 0 && calendar::parse_cron(r->text, cron) && calendar::cron_matches(cron, tm))
    {
      return r->id;
    }
  }
  return 0;
}

// Record text or "N/A".
void AlarmList::record_text(std::uint16_t id, char *out, std::size_t cap) const
{
  const Rule *r = find(id);
  if (r == nullptr)
  {
    std::snprintf(out, cap, "%s", kUnavailable);
    return;
  }
  std::snprintf(out, cap, kRecordFormat, static_cast<unsigned>(r->id), static_cast<unsigned>(r->enabled), r->text);
}

// The list ordered by the masks: every round picks the lowest rule above the previous one (AlarmClock_Find).
void AlarmList::list_text(char *out, std::size_t cap) const
{
  if (head_ == nullptr)
  {
    std::snprintf(out, cap, "%s", kUnavailable);
    return;
  }
  std::snprintf(out, cap, "{");
  CronRule prev{};
  for (std::uint16_t left = count_; left > 0; --left)
  {
    // crone_start of AlarmClock_Find: every field all ones (memset 0xff).
    CronRule best{};
    best.minutes = ~std::uint64_t{0};
    best.hours = ~std::uint32_t{0};
    best.dom = ~std::uint32_t{0};
    best.months = 0xffffu;
    best.dow = 0xffu;
    best.flags = 0xffu;
    const Rule *found = nullptr;
    for (const Rule *r = head_; r != nullptr; r = r->next)
    {
      CronRule cron{};
      if (calendar::parse_cron(r->text, cron) && is_lower(best, cron) && is_lower(cron, prev))
      {
        best = cron;
        found = r;
      }
    }
    if (found == nullptr)
    {
      return;
    }
    const std::size_t used = std::strlen(out);
    if (std::strlen(found->text) + used + kListEntryRoom > cap)
    {
      out[0] = '\0';
      return;
    }
    std::snprintf(out + used, cap - used, kRecordFormat, static_cast<unsigned>(found->id),
                  static_cast<unsigned>(found->enabled), found->text);
    if (left > 1)
    {
      std::strncat(out, ",", cap - std::strlen(out) - 1);
    }
    prev = best;
  }
  std::strncat(out, "}", cap - std::strlen(out) - 1);
}

// The next matching minute after `tm` within a week of minutes.
std::uint16_t AlarmList::next_match(std::tm tm) const
{
  for (std::uint32_t left = kSearchMinutes; left > 0; --left)
  {
    next_minute(tm);
    const std::uint16_t id = match(tm, true);
    if (id != 0)
    {
      return id;
    }
  }
  return 0;
}

} // namespace clu_objects::event_scheduler
