// Tests of the Lua 5.3 argument checks of the static engine (lib/clu/clu_static_engine lua_args.h): luaL_checknumber,
// luaL_checkinteger, lua_isnumber / lua_isinteger, luaL_checkstring with the number-to-text form of Lua 5.3, tonumber
// without a base and the value of a remote CLU reply.  Pure functions; single-threaded test.
// Run: bash .claude/skills/openclu-coding/test.sh test_static_lua_args

#include <unity.h>

#include <cmath>
#include <cstdint>
#include <string_view>

#include "lua_args.h"

namespace se = grenton::static_engine;
namespace ss = grenton::static_script;

namespace
{

// A Get value (an object feature read), which no check converts.
ss::Value get_value()
{
  ss::Value v;
  v.kind = ss::ArgKind::Get;
  return v;
}

// The kind of `v` as an int (for the Unity asserts).
int kind_of(const ss::Value &v)
{
  return static_cast<int>(v.kind);
}

// Asserts that tonumber(`text`) is nil (Lua 5.3 l_str2int / l_str2d refuse it).
void expect_not_number(const char *text)
{
  TEST_ASSERT_EQUAL_INT_MESSAGE(kind_of(se::nil_value()), kind_of(se::to_number(se::text_value(text))), text);
}

} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// luaL_checknumber: integers and floats convert, a numeric string (blanks around it allowed) converts as integer or
// float, a non-numeric string, nil, a boolean and a Get do not.
void test_check_number()
{
  double d = 0;
  TEST_ASSERT_TRUE(se::check_number(se::int_value(-7), d));
  TEST_ASSERT_TRUE(d == -7.0);
  TEST_ASSERT_TRUE(se::check_number(se::float_value(2.5), d));
  TEST_ASSERT_TRUE(d == 2.5);
  TEST_ASSERT_TRUE(se::check_number(se::text_value(" 12 "), d));
  TEST_ASSERT_TRUE(d == 12.0);
  TEST_ASSERT_TRUE(se::check_number(se::text_value("1.5e1"), d));
  TEST_ASSERT_TRUE(d == 15.0);
  TEST_ASSERT_FALSE(se::check_number(se::text_value("12a"), d));
  TEST_ASSERT_FALSE(se::check_number(se::nil_value(), d));
  TEST_ASSERT_FALSE(se::check_number(se::bool_value(true), d));
  TEST_ASSERT_FALSE(se::check_number(get_value(), d));
  TEST_ASSERT_TRUE(se::is_number(se::text_value("3")));
  TEST_ASSERT_FALSE(se::is_number(se::text_value("x")));
}

// luaL_checkinteger: an integer as it is; a float or a numeric string only with an exact integer value inside the
// 64-bit range; 2^63 as a float is outside it, -2^63 inside.
void test_check_integer()
{
  std::int64_t i = 0;
  TEST_ASSERT_TRUE(se::check_integer(se::int_value(42), i));
  TEST_ASSERT_EQUAL_INT64(42, i);
  TEST_ASSERT_TRUE(se::check_integer(se::float_value(3.0), i));
  TEST_ASSERT_EQUAL_INT64(3, i);
  TEST_ASSERT_FALSE(se::check_integer(se::float_value(3.5), i));
  TEST_ASSERT_FALSE(se::check_integer(se::float_value(9223372036854775808.0), i));
  TEST_ASSERT_TRUE(se::check_integer(se::float_value(-9223372036854775808.0), i));
  TEST_ASSERT_TRUE(se::check_integer(se::text_value("17"), i));
  TEST_ASSERT_EQUAL_INT64(17, i);
  TEST_ASSERT_TRUE(se::check_integer(se::text_value("4.0"), i));
  TEST_ASSERT_EQUAL_INT64(4, i);
  TEST_ASSERT_FALSE(se::check_integer(se::text_value("4.25"), i));
  TEST_ASSERT_FALSE(se::check_integer(se::text_value("four"), i));
  TEST_ASSERT_FALSE(se::check_integer(se::bool_value(false), i));
  TEST_ASSERT_TRUE(se::is_integer(se::int_value(1)));
  TEST_ASSERT_FALSE(se::is_integer(se::float_value(1.0)));
  TEST_ASSERT_FALSE(se::is_integer(se::text_value("1")));
}

// luaL_checkstring: a string as it is; an integer "%lld"; a float "%.14g" with ".0" when the text looks like an
// integer (also negative); an exponent form stays as it is; nil and a boolean are refused.
void test_check_string()
{
  char buf[se::kNumberTextMax];
  std::string_view out;
  TEST_ASSERT_TRUE(se::check_string(se::text_value("abc"), buf, out));
  TEST_ASSERT_TRUE(out == "abc");
  TEST_ASSERT_TRUE(se::check_string(se::int_value(-15), buf, out));
  TEST_ASSERT_TRUE(out == "-15");
  TEST_ASSERT_TRUE(se::check_string(se::float_value(2.5), buf, out));
  TEST_ASSERT_TRUE(out == "2.5");
  TEST_ASSERT_TRUE(se::check_string(se::float_value(3.0), buf, out));
  TEST_ASSERT_TRUE(out == "3.0");
  TEST_ASSERT_TRUE(se::check_string(se::float_value(-20.0), buf, out));
  TEST_ASSERT_TRUE(out == "-20.0");
  TEST_ASSERT_TRUE(se::check_string(se::float_value(1e20), buf, out));
  TEST_ASSERT_TRUE(out == "1e+20");
  TEST_ASSERT_FALSE(se::check_string(se::nil_value(), buf, out));
  TEST_ASSERT_FALSE(se::check_string(se::bool_value(true), buf, out));
}

// tonumber without a base: numbers unchanged, numeric strings converted to their subtype, other strings and other
// kinds nil.
void test_to_number()
{
  TEST_ASSERT_EQUAL_INT(kind_of(se::int_value(0)), kind_of(se::to_number(se::int_value(5))));
  TEST_ASSERT_EQUAL_INT(kind_of(se::float_value(0)), kind_of(se::to_number(se::float_value(0.5))));
  ss::Value v = se::to_number(se::text_value("8"));
  TEST_ASSERT_EQUAL_INT(kind_of(se::int_value(0)), kind_of(v));
  TEST_ASSERT_EQUAL_INT64(8, v.integer);
  v = se::to_number(se::text_value("0.25"));
  TEST_ASSERT_EQUAL_INT(kind_of(se::float_value(0)), kind_of(v));
  TEST_ASSERT_TRUE(v.number == 0.25);
  TEST_ASSERT_EQUAL_INT(kind_of(se::nil_value()), kind_of(se::to_number(se::text_value("x"))));
  TEST_ASSERT_EQUAL_INT(kind_of(se::nil_value()), kind_of(se::to_number(se::bool_value(true))));
}

// tonumber: a second sign is no number ("--5", "+-5", "-+5"), Z-865 A5-02.
void test_to_number_refuses_two_signs()
{
  expect_not_number("--5");
  expect_not_number("+-5");
  expect_not_number("-+5");
  expect_not_number("- 5");
}

// luaL_checknumber (DOU:set(0, "nan") of a req: body): "nan", "inf" and "--1" raise "number expected", Z-865 A5-02.
void test_check_number_refuses_nan_inf_two_signs()
{
  double d = 0;
  TEST_ASSERT_FALSE(se::check_number(se::text_value("nan"), d));
  TEST_ASSERT_FALSE(se::check_number(se::text_value("inf"), d));
  TEST_ASSERT_FALSE(se::check_number(se::text_value("--1"), d));
}

// tonumber: inf and nan spellings are no number (l_str2d rejects text with 'n' or 'N'), Z-865 A5-02.
void test_to_number_refuses_inf_and_nan()
{
  expect_not_number("inf");
  expect_not_number("INF");
  expect_not_number("-inf");
  expect_not_number("nan");
  expect_not_number("NaN");
  expect_not_number(" infinity ");
}

// tonumber: a float beyond the double range is +inf / -inf, below it 0 (strtod without errno check), Z-865 A5-02.
void test_to_number_out_of_range_floats()
{
  ss::Value v = se::to_number(se::text_value("1e400"));
  TEST_ASSERT_EQUAL_INT(kind_of(se::float_value(0)), kind_of(v));
  TEST_ASSERT_TRUE(v.number > 0 && std::isinf(v.number));
  v = se::to_number(se::text_value("-1e400"));
  TEST_ASSERT_EQUAL_INT(kind_of(se::float_value(0)), kind_of(v));
  TEST_ASSERT_TRUE(v.number < 0 && std::isinf(v.number));
  v = se::to_number(se::text_value("0.001e309"));
  TEST_ASSERT_TRUE(v.number == 1e306);
  v = se::to_number(se::text_value("12345e308"));
  TEST_ASSERT_TRUE(std::isinf(v.number));
  v = se::to_number(se::text_value("1e-400"));
  TEST_ASSERT_EQUAL_INT(kind_of(se::float_value(0)), kind_of(v));
  TEST_ASSERT_TRUE(v.number == 0.0 && !std::signbit(v.number));
  v = se::to_number(se::text_value("-1e-400"));
  TEST_ASSERT_TRUE(v.number == 0.0 && std::signbit(v.number));
  v = se::to_number(se::text_value("0.0000e999"));
  TEST_ASSERT_EQUAL_INT(kind_of(se::float_value(0)), kind_of(v));
  TEST_ASSERT_TRUE(v.number == 0.0);
}

// tonumber: one sign before a hex integer and blanks around it convert ("-0x10" is -16, " +7 " is 7).
void test_to_number_one_sign()
{
  ss::Value v = se::to_number(se::text_value("-0x10"));
  TEST_ASSERT_EQUAL_INT(kind_of(se::int_value(0)), kind_of(v));
  TEST_ASSERT_EQUAL_INT64(-16, v.integer);
  v = se::to_number(se::text_value(" +7 "));
  TEST_ASSERT_EQUAL_INT64(7, v.integer);
  v = se::to_number(se::text_value("-2.5"));
  TEST_ASSERT_TRUE(v.number == -2.5);
}

// A remote CLU reply: "true" / "false" booleans, "nil" nil, numerals as integer or float, any other text a string.
void test_reply_value()
{
  ss::Value v = se::reply_value("true");
  TEST_ASSERT_EQUAL_INT(kind_of(se::bool_value(true)), kind_of(v));
  TEST_ASSERT_EQUAL_INT64(1, v.integer);
  TEST_ASSERT_EQUAL_INT64(0, se::reply_value("false").integer);
  TEST_ASSERT_EQUAL_INT(kind_of(se::nil_value()), kind_of(se::reply_value("nil")));
  TEST_ASSERT_EQUAL_INT(kind_of(se::int_value(0)), kind_of(se::reply_value("21")));
  TEST_ASSERT_EQUAL_INT(kind_of(se::float_value(0)), kind_of(se::reply_value("21.5")));
  v = se::reply_value("on");
  TEST_ASSERT_EQUAL_INT(kind_of(se::text_value("")), kind_of(v));
  TEST_ASSERT_TRUE(v.text == "on");
}

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_check_number);
  RUN_TEST(test_check_integer);
  RUN_TEST(test_check_string);
  RUN_TEST(test_to_number);
  RUN_TEST(test_reply_value);
  RUN_TEST(test_to_number_refuses_two_signs);
  RUN_TEST(test_to_number_refuses_inf_and_nan);
  RUN_TEST(test_check_number_refuses_nan_inf_two_signs);
  RUN_TEST(test_to_number_out_of_range_floats);
  RUN_TEST(test_to_number_one_sign);
  return UNITY_END();
}
