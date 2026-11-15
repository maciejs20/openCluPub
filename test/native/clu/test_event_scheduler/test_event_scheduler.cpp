// Purpose: native tests of the EventScheduler (class 43): the rule list (limits of 16 rules and 23 characters, the
// duplicate and bad rules, id reuse, the order of the list by masks, the next-rule scan with the week wrap and the
// day of month that does not move) and the Lua plugin (OnEvent once per minute only while RUNNING, the delete codes,
// the rules restored from a:\SETTINGS.USR at OBJECT:new, the pool of 64).
// Run: bash .claude/skills/openclu-coding/test.sh test_event_scheduler

#include "event_scheduler/alarm_list.h"
#include "object_settings/settings_usr.h"
#include "../../support/md5_ref.h"
#include "../../support/settings_file.h"
#include "../../support/vm_fixture.h"

#include <unity.h>

#include <cstring>
#include <string>

namespace
{

namespace es = clu_objects::event_scheduler;
using test_support::fixture_eval;
using test_support::fixture_load;

// A tm of 1970-01-01 (Thursday) at `h`:`m`.
std::tm at(int h, int m)
{
  std::tm tm{};
  tm.tm_year = 70;
  tm.tm_mday = 1;
  tm.tm_wday = 4;
  tm.tm_hour = h;
  tm.tm_min = m;
  return tm;
}

} // namespace

// Unity hook: the RTC starts at 0 and no a:\\SETTINGS.USR.
void setUp()
{
  test_support::fixture_uptime() = 0;
  test_support::erase_settings();
}

// Unity hook after each test.
void tearDown()
{
}

// New rules: 23 characters accepted, 24 refused, empty, bad CRON and duplicate masks refused, the 17th refused.
void test_list_add_limits()
{
  es::AlarmList list;
  TEST_ASSERT_EQUAL_UINT16(0, list.add(""));
  TEST_ASSERT_EQUAL_UINT16(0, list.add("x y z"));
  TEST_ASSERT_EQUAL_UINT16(1, list.add("0 7 * * 1,2,3,4,5,6,0  "));
  TEST_ASSERT_EQUAL_UINT16(0, list.add("0 7 * * 1,2,3,4,5,6,0   "));
  TEST_ASSERT_EQUAL_UINT16(0, list.add("0 7 * * 0-6"));
  for (int i = 1; i < 16; ++i)
  {
    TEST_ASSERT_NOT_EQUAL(0, list.add((std::to_string(i) + " 8 * * *").c_str()));
  }
  TEST_ASSERT_EQUAL_UINT16(16, list.count());
  TEST_ASSERT_EQUAL_UINT16(0, list.add("30 9 * * *"));
}

// Ids: the smallest free one is reused after a delete.
void test_list_id_reuse()
{
  es::AlarmList list;
  list.add("0 1 * * *");
  list.add("0 2 * * *");
  list.add("0 3 * * *");
  TEST_ASSERT_TRUE(list.remove(2));
  TEST_ASSERT_EQUAL_UINT16(2, list.add("0 4 * * *"));
  TEST_ASSERT_EQUAL_UINT16(4, list.add("0 5 * * *"));
}

// List order by the masks (hours first, then minutes): not by id or insertion.
void test_list_order_by_masks()
{
  es::AlarmList list;
  list.add("30 22 * * *");
  list.add("0 7 * * 1-5");
  list.find(1)->enabled = 0;
  char out[es::kTextCap];
  list.list_text(out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("{{2, 1, \"0 7 * * 1-5\"},{1, 0, \"30 22 * * *\"}}", out);
  es::AlarmList empty;
  empty.list_text(out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("N/A", out);
  list.record_text(9, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("N/A", out);
}

// Match: the first enabled rule in list order, nothing while stopped.
void test_list_match_first_enabled()
{
  es::AlarmList list;
  list.add("0 7 * * *");
  list.add("0 7 * * 4");
  TEST_ASSERT_EQUAL_UINT16(1, list.match(at(7, 0), true));
  TEST_ASSERT_EQUAL_UINT16(0, list.match(at(7, 0), false));
  list.find(1)->enabled = 0;
  TEST_ASSERT_EQUAL_UINT16(2, list.match(at(7, 0), true));
}

// Next rule: the scan starts one minute later, wraps the week by tm_wday and keeps tm_mday (a day-of-month rule of
// another day is never found).
void test_list_next_scan()
{
  es::AlarmList list;
  list.add("0 7 * * 3");
  TEST_ASSERT_EQUAL_UINT16(1, list.next_match(at(7, 0)));
  es::AlarmList dom;
  dom.add("0 7 2 * *");
  TEST_ASSERT_EQUAL_UINT16(0, dom.next_match(at(7, 0)));
}

// Plugin: OnEvent once in the matching minute while RUNNING (the minute latch runs while stopped too); State 0 does
// nothing; CurrentRule and NextRule.
void test_plugin_on_event()
{
  fixture_load("EVT = OBJECT:new(43, \"EVT1\")\n"
               "ev = 0\nEVT:add_event(2, function() ev = ev + 1 end)\n");
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("EVT:execute(2, '2 0 * * *')").c_str());
  std::uint32_t now = test_support::fixture_ticks(0, 650);
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("ev").c_str());
  fixture_eval("EVT:set(5, 0)");
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("EVT:get(5)").c_str());
  fixture_eval("EVT:execute(0)");
  TEST_ASSERT_EQUAL_STRING("{1, 1, \"2 0 * * *\"}", fixture_eval("EVT:get(2)").c_str());
  now = test_support::fixture_ticks(now, 600);
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("ev").c_str());
  TEST_ASSERT_EQUAL_STRING("{1, 1, \"2 0 * * *\"}", fixture_eval("EVT:get(1)").c_str());
  test_support::fixture_ticks(now, 50);
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("ev").c_str());
  TEST_ASSERT_EQUAL_STRING("15", fixture_eval("EVT:get(4)").c_str());
}

// Plugin: delete codes 0 / 1 with OnRuleDelete; DeleteAllRules (method 9) 1 on an empty list; a nil rule is a Lua
// error.
void test_plugin_delete_codes()
{
  fixture_load("EVT = OBJECT:new(43, \"EVT1\")\n"
               "del = 0\nEVT:add_event(4, function() del = del + 1 end)\n");
  fixture_eval("EVT:execute(2, '0 7 * * *')");
  fixture_eval("EVT:execute(2, '0 8 * * *')");
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("EVT:execute(3, 5)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("EVT:execute(3, 0)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("EVT:execute(3, 1)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("EVT:execute(9)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("EVT:execute(9)").c_str());
  TEST_ASSERT_EQUAL_STRING("2", fixture_eval("del").c_str());
  TEST_ASSERT_EQUAL_STRING("N/A", fixture_eval("EVT:get(0)").c_str());
  TEST_ASSERT_TRUE(test_support::fixture_error("EVT:execute(2, nil)"));
}

// Plugin: the rules come back from a:\\SETTINGS.USR at OBJECT:new after a restart (state not kept: STOPPED).
void test_plugin_restore_at_construct()
{
  fixture_load("EVT = OBJECT:new(43, \"EVT1\")\n");
  fixture_eval("EVT:execute(2, '0 7 * * *')");
  fixture_eval("EVT:execute(2, '0 8 * * *')");
  fixture_eval("EVT:execute(6, 1)");
  fixture_eval("EVT:execute(0)");
  TEST_ASSERT_TRUE(test_support::flush_settings());
  test_support::restore_settings();
  fixture_load("EVT = OBJECT:new(43, \"EVT1\")\n");
  TEST_ASSERT_EQUAL_STRING("2", fixture_eval("EVT:get(3)").c_str());
  TEST_ASSERT_EQUAL_STRING("{{1, 0, \"0 7 * * *\"},{2, 1, \"0 8 * * *\"}}", fixture_eval("EVT:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("EVT:get(5)").c_str());
}

// Pool of 64: the 65th OBJECT:new(43) is nil.
void test_plugin_pool_of_64()
{
  std::string om;
  for (int i = 1; i <= 65; ++i)
  {
    om += "E" + std::to_string(i) + " = OBJECT:new(43, \"EVT" + std::to_string(i) + "\")\n";
  }
  fixture_load(om);
  TEST_ASSERT_EQUAL_STRING("true", fixture_eval("E65 == nil and E64 ~= nil").c_str());
}

// Unity test runner.
int main()
{
  if (!test_support::fixture_open())
  {
    return 1;
  }
  clu_objects::object_settings::set_md5(&test_support::md5_parts);
  UNITY_BEGIN();
  RUN_TEST(test_list_add_limits);
  RUN_TEST(test_list_id_reuse);
  RUN_TEST(test_list_order_by_masks);
  RUN_TEST(test_list_match_first_enabled);
  RUN_TEST(test_list_next_scan);
  RUN_TEST(test_plugin_on_event);
  RUN_TEST(test_plugin_delete_codes);
  RUN_TEST(test_plugin_restore_at_construct);
  RUN_TEST(test_plugin_pool_of_64);
  return UNITY_END();
}
