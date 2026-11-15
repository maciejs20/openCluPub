// F-32 on the values of P-10 and the real-CLU pairs of Z-588 / Z-589: one value on the stack, not the whole UDP frame.
// Run: bash .claude/skills/openclu-coding/test.sh test_readable_result

#include "readable_result.h"

#include <unity.h>

#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace
{

// Runs "return <expression>" in a fresh state; the state with the results, or nullptr when it fails (closed).
lua_State *run_return(const char *expression)
{
  lua_State *state = luaL_newstate();
  luaL_openlibs(state);
  char chunk[160];
  std::snprintf(chunk, sizeof chunk, "return %s", expression);
  if (luaL_loadstring(state, chunk) != LUA_OK || lua_pcall(state, 0, LUA_MULTRET, 0) != LUA_OK)
  {
    lua_close(state);
    return nullptr;
  }
  return state;
}

// Checks the readable text of the results of expression against expect.
void expect_expr(const char *expression, const char *expect)
{
  lua_State *state = run_return(expression);
  TEST_ASSERT_NOT_NULL(state);
  char out[160] = {};
  TEST_ASSERT_TRUE(grenton::runtime::format_readable(state, 1, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(expect, out);
  lua_close(state);
}

// Integers are written as decimals without a fraction.
void test_integers_stay_decimal()
{
  expect_expr("1", "1");
  expect_expr("0x7fffffff+1", "2147483648");
  expect_expr("7//2", "3");
  expect_expr("math.maxinteger", "9223372036854775807");
  expect_expr("math.mininteger", "-9223372036854775808");
}

// Other numbers are written with two decimals.
void test_other_numbers_use_two_decimals()
{
  expect_expr("1.5", "1.50");
  expect_expr("3/2", "1.50");
  expect_expr("-0.004", "-0.00");
  expect_expr("1e15+0.5", "1000000000000000.50");
  expect_expr("0.005", "0.01");
}

// Z-588: a float with an integral value is written like an integer, saturated like the CLU's __aeabi_d2lz (pairs
// measured on the real CLU 2026-10-18).
void test_integral_floats_like_clu()
{
  expect_expr("2.0", "2");
  expect_expr("10/2", "5");
  expect_expr("1e15", "1000000000000000");
  expect_expr("2^31", "2147483648");
  expect_expr("-2^31", "-2147483648");
  expect_expr("2^53", "9007199254740992");
  expect_expr("2^63", "9223372036854775807");
  expect_expr("1/0", "9223372036854775807");
  expect_expr("-1/0", "-9223372036854775808");
  expect_expr("-2^63", "-9223372036854775808");
  expect_expr("-0.0", "0");
  expect_expr("math.tointeger(2^53) + 1", "9007199254740992");
}

// Z-588: NaN fails the integral test and goes through "%.2f" (the CLU and the panel print "nan"; the host's sign of
// 0/0 may add a minus, so the text is compared with "%.2f" of the same value).
void test_nan_uses_two_decimals_path()
{
  lua_State *state = run_return("0/0");
  TEST_ASSERT_NOT_NULL(state);
  char want[16];
  std::snprintf(want, sizeof want, "%.2f", static_cast<double>(lua_tonumber(state, 1)));
  char out[16] = {};
  TEST_ASSERT_TRUE(grenton::runtime::format_readable(state, 1, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(want, out);
  TEST_ASSERT_TRUE(std::strstr(out, "nan") != nullptr);
  lua_close(state);
}

// True when `s` is `prefix` followed by bare lower-case hex digits only (the CLU pointer form, no "0x").
bool is_clu_pointer_text(const char *s, const char *prefix)
{
  const std::size_t n = std::strlen(prefix);
  if (std::strncmp(s, prefix, n) != 0 || s[n] == '\0' || s[n] == '0')
  {
    return false;
  }
  for (const char *p = s + n; *p != '\0'; ++p)
  {
    if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f')))
    {
      return false;
    }
  }
  return true;
}

// Z-589: tostring() of a table and a function and the req text of a table and a userdata give the pointer as bare
// lower-case hex like the CLU ("table: 701eb5f0").
void test_pointer_text_like_clu()
{
  for (const char *expr : {"tostring({})", "tostring(print)"})
  {
    lua_State *state = run_return(expr);
    TEST_ASSERT_NOT_NULL(state);
    const char *text = lua_tostring(state, 1);
    TEST_ASSERT_NOT_NULL(text);
    TEST_ASSERT_TRUE_MESSAGE(is_clu_pointer_text(text, std::strncmp(text, "table", 5) == 0 ? "table: " : "function: "),
                             text);
    lua_close(state);
  }
  lua_State *state = run_return("{}");
  TEST_ASSERT_NOT_NULL(state);
  char out[64] = {};
  TEST_ASSERT_TRUE(grenton::runtime::format_readable(state, 1, out, sizeof out));
  TEST_ASSERT_TRUE_MESSAGE(is_clu_pointer_text(out, "table: "), out);
  lua_close(state);
  state = luaL_newstate();
  lua_newuserdata(state, 8);
  TEST_ASSERT_TRUE(grenton::runtime::format_readable(state, 1, out, sizeof out));
  TEST_ASSERT_TRUE_MESSAGE(is_clu_pointer_text(out, "userdata: "), out);
  lua_close(state);
}

// Z-589: the snprintf wrapper of the Lua build leaves other formats unchanged (numbers of tostring, string.format).
void test_other_lua_formats_unchanged()
{
  lua_State *state = run_return("tostring(1.5) .. '|' .. string.format('%5.1f|%d|%x', 2.25, 7, 255)");
  TEST_ASSERT_NOT_NULL(state);
  TEST_ASSERT_EQUAL_STRING("1.5|  2.2|7|ff", lua_tostring(state, 1));
  lua_close(state);
}

// Booleans, nil and strings are written as words and text.
void test_words_and_text()
{
  expect_expr("true", "true");
  expect_expr("false", "false");
  expect_expr("nil", "nil");
  expect_expr("\"a:b\"", "a:b");
  expect_expr("\"0d1cef01\"", "0d1cef01");
}

// A table is written starting with its type.
void test_table_starts_with_type()
{
  lua_State *state = run_return("{}");
  TEST_ASSERT_NOT_NULL(state);
  char out[160] = {};
  TEST_ASSERT_TRUE(grenton::runtime::format_readable(state, 1, out, sizeof out));
  TEST_ASSERT_TRUE(std::strncmp(out, "table: ", 7) == 0);
  lua_close(state);
}

// Two results stay two slots of the answer.
void test_two_results_are_still_two_slots()
{
  lua_State *state = run_return("1, 2");
  TEST_ASSERT_NOT_NULL(state);
  TEST_ASSERT_EQUAL_INT(2, lua_gettop(state));
  char out[32] = {};
  TEST_ASSERT_TRUE(grenton::runtime::format_readable(state, 1, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("1", out);
  TEST_ASSERT_TRUE(grenton::runtime::format_readable(state, 2, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("2", out);
  lua_close(state);
}

// A syntax error gives no formatted result.
void test_syntax_error_does_not_format()
{
  lua_State *state = luaL_newstate();
  TEST_ASSERT_TRUE(luaL_loadstring(state, "return )") != LUA_OK);
  lua_close(state);
}

} // namespace

void setUp() {}
void tearDown() {}

// Test runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_integers_stay_decimal);
  RUN_TEST(test_other_numbers_use_two_decimals);
  RUN_TEST(test_integral_floats_like_clu);
  RUN_TEST(test_nan_uses_two_decimals_path);
  RUN_TEST(test_pointer_text_like_clu);
  RUN_TEST(test_other_lua_formats_unchanged);
  RUN_TEST(test_words_and_text);
  RUN_TEST(test_table_starts_with_type);
  RUN_TEST(test_two_results_are_still_two_slots);
  RUN_TEST(test_syntax_error_does_not_format);
  return UNITY_END();
}
