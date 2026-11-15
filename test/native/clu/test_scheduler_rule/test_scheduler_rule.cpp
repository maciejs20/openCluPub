// Purpose: native tests of the Scheduler rule logic (class 16 and the hidden Scheduler of the Thermostat):
// dictionary lookup with the bytes outside the table, Data parser codes and partial updates, the value formula
// (unsigned sum, uint32 product, double quotient) and the week position.
// Run: bash .claude/skills/openclu-coding/test.sh test_scheduler_rule

#include "scheduler/schedule_rule.h"

#include <unity.h>

#include <cmath>
#include <cstring>
#include <ctime>

using namespace clu_objects::scheduler;

namespace
{

char g_data[kDataLen + 1];

// Fills g_data with 672 pairs `pair` and the 6-character tail `tail`.
void make_data(const char *pair, const char *tail)
{
  for (std::size_t k = 0; k < kSlots; ++k)
  {
    g_data[k * 2] = pair[0];
    g_data[k * 2 + 1] = pair[1];
  }
  std::memcpy(g_data + kOffsetSignPos, tail, 6);
  g_data[kDataLen] = '\0';
}

} // namespace

// Unity hook before each test.
void setUp()
{
}

// Unity hook after each test.
void tearDown()
{
}

// Dictionary: digits, letters, punctuation, invalid characters, the high bytes and the bytes outside the table.
void test_dict_values_match_clu_table()
{
  TEST_ASSERT_EQUAL_UINT8(0, dict_value('0'));
  TEST_ASSERT_EQUAL_UINT8(9, dict_value('9'));
  TEST_ASSERT_EQUAL_UINT8(10, dict_value('a'));
  TEST_ASSERT_EQUAL_UINT8(35, dict_value('z'));
  TEST_ASSERT_EQUAL_UINT8(36, dict_value('A'));
  TEST_ASSERT_EQUAL_UINT8(61, dict_value('Z'));
  TEST_ASSERT_EQUAL_UINT8(62, dict_value(' '));
  TEST_ASSERT_EQUAL_UINT8(89, dict_value('~'));
  TEST_ASSERT_EQUAL_UINT8(0xFF, dict_value('"'));
  TEST_ASSERT_EQUAL_UINT8(0xFF, dict_value('\\'));
  TEST_ASSERT_EQUAL_UINT8(0xFF, dict_value(0x7F));
  TEST_ASSERT_EQUAL_UINT8(0xFF, dict_value(0x80));
  TEST_ASSERT_EQUAL_UINT8(90, dict_value(0xA7));
  TEST_ASSERT_EQUAL_UINT8(127, dict_value(0xF7));
  TEST_ASSERT_EQUAL_UINT8(101, dict_value(0xF8));
  TEST_ASSERT_EQUAL_UINT8(0, dict_value(0xFF));
  TEST_ASSERT_EQUAL_UINT8(37, dict_value(0x00));
  TEST_ASSERT_EQUAL_UINT8(0, dict_value(0x03));
}

// Production rule: every pair "#/" = 64 * 90 + 73 = 5833, "+00:30" = offset 0, divide by 270.
void test_parse_production_rule()
{
  make_data("#/", "+00:30");
  Rule rule;
  TEST_ASSERT_EQUAL_INT(0, parse_rule(g_data, rule));
  TEST_ASSERT_EQUAL_UINT16(5833, rule.slots[0]);
  TEST_ASSERT_EQUAL_UINT16(5833, rule.slots[671]);
  TEST_ASSERT_EQUAL_INT32(0, rule.offset);
  TEST_ASSERT_EQUAL_INT32(270, rule.mul_div);
  TEST_ASSERT_FALSE(rule.multiply);
  TEST_ASSERT_EQUAL_FLOAT(static_cast<float>(5833.0 / 270.0), rule_value(5833, rule));
}

// Invalid first character of pair 5: code 2006, slot 5 cleared, earlier slots written, later ones untouched.
void test_parse_pair_first_char_invalid_partial()
{
  make_data("#/", "+00:30");
  g_data[10] = '"';
  Rule rule;
  rule.slots[6] = 77;
  TEST_ASSERT_EQUAL_INT(2006, parse_rule(g_data, rule));
  TEST_ASSERT_EQUAL_UINT16(5833, rule.slots[4]);
  TEST_ASSERT_EQUAL_UINT16(0, rule.slots[5]);
  TEST_ASSERT_EQUAL_UINT16(77, rule.slots[6]);
}

// Invalid second character: the slot keeps d0 * 90.
void test_parse_pair_second_char_invalid_keeps_first()
{
  make_data("#/", "+00:30");
  g_data[1] = '%';
  Rule rule;
  TEST_ASSERT_EQUAL_INT(2001, parse_rule(g_data, rule));
  TEST_ASSERT_EQUAL_UINT16(64 * 90, rule.slots[0]);
}

// A byte below 32 in the second character is refused before the first lookup: slot 0.
void test_parse_pair_control_byte_checked_first()
{
  make_data("#/", "+00:30");
  g_data[3] = '\t';
  Rule rule;
  TEST_ASSERT_EQUAL_INT(2002, parse_rule(g_data, rule));
  TEST_ASSERT_EQUAL_UINT16(0, rule.slots[1]);
}

// Tail codes: offset digit 3001, sign 3002 (offset unchanged), mul digit 3003, mul 0 3005 (stored), operator
// 3004 (mul_div stored).
void test_parse_tail_codes()
{
  Rule rule;
  make_data("00", "+0\"*01");
  TEST_ASSERT_EQUAL_INT(3001, parse_rule(g_data, rule));
  rule.offset = 5;
  make_data("00", "x01*01");
  TEST_ASSERT_EQUAL_INT(3002, parse_rule(g_data, rule));
  TEST_ASSERT_EQUAL_INT32(5, rule.offset);
  make_data("00", "-01*\"1");
  TEST_ASSERT_EQUAL_INT(3003, parse_rule(g_data, rule));
  TEST_ASSERT_EQUAL_INT32(-1, rule.offset);
  make_data("00", "+01*00");
  TEST_ASSERT_EQUAL_INT(3005, parse_rule(g_data, rule));
  TEST_ASSERT_EQUAL_INT32(0, rule.mul_div);
  make_data("00", "+01/02");
  TEST_ASSERT_EQUAL_INT(3004, parse_rule(g_data, rule));
  TEST_ASSERT_EQUAL_INT32(2, rule.mul_div);
}

// Tail bytes below 32 are looked up like the CLU (outside the table, H-6): 0x03 reads 0, so "+\x03\x03" is offset 0.
void test_parse_tail_control_bytes_read_outside_table()
{
  make_data("00", "+\x03\x03*01");
  Rule rule;
  rule.offset = 9;
  TEST_ASSERT_EQUAL_INT(0, parse_rule(g_data, rule));
  TEST_ASSERT_EQUAL_INT32(0, rule.offset);
  TEST_ASSERT_TRUE(rule.multiply);
}

// Production SCH5947: "+00:~~" divides by 8099 (89 * 90 + 89); raw 48 gives the exact float 48 / 8099.
void test_value_divide_8099_exact()
{
  make_data("0M", "+00:~~");
  Rule rule;
  TEST_ASSERT_EQUAL_INT(0, parse_rule(g_data, rule));
  TEST_ASSERT_EQUAL_UINT16(48, rule.slots[0]);
  TEST_ASSERT_EQUAL_INT32(8099, rule.mul_div);
  TEST_ASSERT_EQUAL_FLOAT(static_cast<float>(48.0 / 8099.0), rule_value(48, rule));
}

// The sum is unsigned: raw 50 with offset -100 multiplied by 1 is 4294967246 as a float.
void test_value_unsigned_sum()
{
  Rule rule;
  rule.offset = -100;
  rule.mul_div = 1;
  rule.multiply = true;
  TEST_ASSERT_EQUAL_FLOAT(static_cast<float>(4294967246u), rule_value(50, rule));
  rule.multiply = false;
  TEST_ASSERT_EQUAL_FLOAT(static_cast<float>(4294967246.0), rule_value(50, rule));
}

// Divide by 0 (never parsed): 0 / 0 is NaN, a positive raw value gives inf.
void test_value_divide_by_zero()
{
  const Rule rule;
  TEST_ASSERT_TRUE(std::isnan(rule_value(0, rule)));
  TEST_ASSERT_TRUE(std::isinf(rule_value(3, rule)));
}

// Week position: Sunday 00:00 = 0, Monday 01:16 = 101, Saturday 23:59 = 671.
void test_position_of_week()
{
  std::tm tm{};
  TEST_ASSERT_EQUAL_INT(0, position(tm));
  tm.tm_wday = 1;
  tm.tm_hour = 1;
  tm.tm_min = 16;
  TEST_ASSERT_EQUAL_INT(101, position(tm));
  tm.tm_wday = 6;
  tm.tm_hour = 23;
  tm.tm_min = 59;
  TEST_ASSERT_EQUAL_INT(671, position(tm));
}

// Unity test runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_dict_values_match_clu_table);
  RUN_TEST(test_parse_production_rule);
  RUN_TEST(test_parse_pair_first_char_invalid_partial);
  RUN_TEST(test_parse_pair_second_char_invalid_keeps_first);
  RUN_TEST(test_parse_pair_control_byte_checked_first);
  RUN_TEST(test_parse_tail_codes);
  RUN_TEST(test_parse_tail_control_bytes_read_outside_table);
  RUN_TEST(test_value_divide_8099_exact);
  RUN_TEST(test_value_unsigned_sum);
  RUN_TEST(test_value_divide_by_zero);
  RUN_TEST(test_position_of_week);
  return UNITY_END();
}
