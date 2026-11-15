// Purpose: native tests of the Push object (class 31) of a CLU without a cloud connection: the text lengths 0 / 500 /
// 501 with their 0-result answers, the clear methods, the interval (0 refused), LastSendTime nil, OnOverflow on every
// Send from the 11th, no OnSend, and the pool of 64.
// Run: bash .claude/skills/openclu-coding/test.sh test_push

#include "../../support/vm_fixture.h"

#include <unity.h>

#include <string>

namespace
{

using test_support::fixture_eval;
using test_support::fixture_load;

} // namespace

// Unity hook: the RTC starts at 0.
void setUp()
{
  test_support::fixture_uptime() = 0;
}

// Unity hook after each test.
void tearDown()
{
}

// Texts: 1..500 stored (nil), "" and 501 give no result; Message nil before a set and after ClearMessage.
void test_push_texts()
{
  fixture_load("PSH = OBJECT:new(31, \"PSH1\")\n");
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PSH:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("select('#', PSH:execute(0, ''))").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("select('#', PSH:execute(0, string.rep('a', 501)))").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PSH:execute(0, string.rep('a', 500))").c_str());
  TEST_ASSERT_EQUAL_STRING("500", fixture_eval("#PSH:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PSH:set(1, 'Alarm')").c_str());
  TEST_ASSERT_EQUAL_STRING("Alarm", fixture_eval("PSH:get(1)").c_str());
  fixture_eval("PSH:execute(1)");
  fixture_eval("PSH:execute(3)");
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PSH:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PSH:get(1)").c_str());
}

// Interval: default 1, 0 refused with no result, a positive number stored as uint32.
void test_push_interval()
{
  fixture_load("PSH = OBJECT:new(31, \"PSH1\")\n");
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("PSH:get(3)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("select('#', PSH:set(3, 0))").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PSH:execute(5, 30.7)").c_str());
  TEST_ASSERT_EQUAL_STRING("30", fixture_eval("PSH:get(3)").c_str());
}

// Send x 11: the 11th raises one OnOverflow, every later one another; OnSend never; LastSendTime stays nil.
void test_push_queue_overflow()
{
  fixture_load("PSH = OBJECT:new(31, \"PSH1\")\n"
               "sent, over = 0, 0\n"
               "PSH:add_event(0, function() sent = sent + 1 end)\n"
               "PSH:add_event(1, function() over = over + 1 end)\n");
  fixture_eval("(function() for i = 1, 10 do PSH:execute(4) end end)()");
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("over").c_str());
  fixture_eval("PSH:execute(4)");
  TEST_ASSERT_EQUAL_STRING("1", fixture_eval("over").c_str());
  fixture_eval("PSH:execute(4)");
  TEST_ASSERT_EQUAL_STRING("2", fixture_eval("over").c_str());
  test_support::fixture_ticks(0, 100);
  TEST_ASSERT_EQUAL_STRING("0", fixture_eval("sent").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", fixture_eval("PSH:get(2)").c_str());
}

// Pool of 64: the 65th OBJECT:new(31) is nil.
void test_push_pool_of_64()
{
  std::string om;
  for (int i = 1; i <= 65; ++i)
  {
    om += "P" + std::to_string(i) + " = OBJECT:new(31, \"PSH" + std::to_string(i) + "\")\n";
  }
  fixture_load(om);
  TEST_ASSERT_EQUAL_STRING("true", fixture_eval("P65 == nil and P64 ~= nil").c_str());
}

// Unity test runner.
int main()
{
  if (!test_support::fixture_open())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_push_texts);
  RUN_TEST(test_push_interval);
  RUN_TEST(test_push_queue_overflow);
  RUN_TEST(test_push_pool_of_64);
  return UNITY_END();
}
