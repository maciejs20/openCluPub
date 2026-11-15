// Native tests of the CLU emergency mode decisions (lib/clu/clu_emergency, Z-106).
// Run: bash .claude/skills/openclu-coding/test.sh test_clu_emergency

#include <unity.h>

#include <cstring>
#include <string>

#include "clu_emergency.h"

// Unity hooks (no shared state).
void setUp() {}
void tearDown() {}

// The default script is the text of LuaRunEmergency (dump:445543), CRLF line ends included.
void test_default_script_is_clu_text()
{
  TEST_ASSERT_EQUAL_STRING("SYSTEM.Init()\r\nfunction checkAlive()\r\n     return \"emergency\"\r\nend\r\n\r\n"
                           "repeat\r\n        SYSTEM.Loop()\r\nuntil 1==2\r\n",
                           clu_emergency::kDefaultScript);
}

// _get_emergency_reason: main.lua present → empty; missing → hint by config.txt presence.
void test_reason_by_file_presence()
{
  TEST_ASSERT_EQUAL_STRING("", clu_emergency::reason(true, true));
  TEST_ASSERT_EQUAL_STRING("", clu_emergency::reason(true, false));
  TEST_ASSERT_EQUAL_STRING("no file \"a:\\main.lua\". Suggestion: send configuration",
                           clu_emergency::reason(false, true));
  TEST_ASSERT_EQUAL_STRING("no file \"a:\\config.txt\", \"a:\\main.lua\". Suggestion: discovery",
                           clu_emergency::reason(false, false));
}

// An error is appended only when the history does not contain it yet; empty errors never.
void test_error_appended_once()
{
  TEST_ASSERT_TRUE(clu_emergency::error_needs_append("", "om:3: boom"));
  TEST_ASSERT_TRUE(clu_emergency::error_needs_append(nullptr, "om:3: boom"));
  TEST_ASSERT_FALSE(clu_emergency::error_needs_append("user:1: x\nom:3: boom\n", "om:3: boom"));
  TEST_ASSERT_TRUE(clu_emergency::error_needs_append("om:3: boom\n", "om:4: boom"));
  TEST_ASSERT_FALSE(clu_emergency::error_needs_append("abc", ""));
}

// The telnet line is the exact LOG_CLU text; a buffer one byte short gives 0.
void test_format_line_exact_text()
{
  char out[160];
  const std::size_t n = clu_emergency::format_line("R", "e1\ne2\n", out, sizeof out);
  const char *expected = "[CLU] Emergency mode caused by:\nR\nHistorical LUA logs:\ne1\ne2\n\n";
  TEST_ASSERT_EQUAL_STRING(expected, out);
  TEST_ASSERT_EQUAL_UINT(std::strlen(expected), n);
  TEST_ASSERT_EQUAL_UINT(0, clu_emergency::format_line("R", "e1\ne2\n", out, std::strlen(expected)));
  TEST_ASSERT_EQUAL_UINT(std::strlen(expected), clu_emergency::format_line("R", "e1\ne2\n", out, n + 1));
}

// The first line comes 2000 ms after start, then every 2000 ms from the previous one; none after stop.
void test_ticker_every_two_seconds()
{
  clu_emergency::Ticker ticker;
  TEST_ASSERT_FALSE(ticker.due(0));
  ticker.start(1000);
  TEST_ASSERT_TRUE(ticker.active());
  TEST_ASSERT_FALSE(ticker.due(2999));
  TEST_ASSERT_TRUE(ticker.due(3000));
  TEST_ASSERT_FALSE(ticker.due(3000));
  TEST_ASSERT_FALSE(ticker.due(4999));
  TEST_ASSERT_TRUE(ticker.due(5100));
  TEST_ASSERT_FALSE(ticker.due(7099));
  TEST_ASSERT_TRUE(ticker.due(7100));
  ticker.stop();
  TEST_ASSERT_FALSE(ticker.due(20000));
}

// The period is wrap-safe across the 32-bit clock.
void test_ticker_across_clock_wrap()
{
  clu_emergency::Ticker ticker;
  ticker.start(0xFFFFFF00u);
  TEST_ASSERT_FALSE(ticker.due(0x00000100u));
  TEST_ASSERT_TRUE(ticker.due(0x000006D0u));
}

// Test runner.
// Lua_Task: a load that fails in under 5 s with main.lua present renames it and restarts; 4999 ms is
// quick, 5000 ms is not (`< 5`), and without main.lua there is nothing to rename (emergency at once).
void test_load_failure_action()
{
  TEST_ASSERT_TRUE(clu_emergency::FailAction::RenameAndRestart == clu_emergency::on_load_failure(true, 0));
  TEST_ASSERT_TRUE(clu_emergency::FailAction::RenameAndRestart == clu_emergency::on_load_failure(true, 4999));
  TEST_ASSERT_TRUE(clu_emergency::FailAction::Emergency == clu_emergency::on_load_failure(true, 5000));
  TEST_ASSERT_TRUE(clu_emergency::FailAction::Emergency == clu_emergency::on_load_failure(false, 0));
  TEST_ASSERT_EQUAL_STRING("BAD_M.LUA", clu_emergency::kBadMainName);
}

// Z-881: a read error during the load gives ReadError in every case (no rename, even for a quick end with main.lua);
// without it the CLU rule of on_load_failure() applies unchanged (4999 ms quick, 5000 ms not).
void test_after_load_failure_read_error_first()
{
  using clu_emergency::FailAction;
  TEST_ASSERT_TRUE(FailAction::ReadError == clu_emergency::after_load_failure(true, true, 0));
  TEST_ASSERT_TRUE(FailAction::ReadError == clu_emergency::after_load_failure(true, true, 4999));
  TEST_ASSERT_TRUE(FailAction::ReadError == clu_emergency::after_load_failure(true, true, 5000));
  TEST_ASSERT_TRUE(FailAction::ReadError == clu_emergency::after_load_failure(true, false, 0));
  TEST_ASSERT_TRUE(FailAction::RenameAndRestart == clu_emergency::after_load_failure(false, true, 4999));
  TEST_ASSERT_TRUE(FailAction::Emergency == clu_emergency::after_load_failure(false, true, 5000));
  TEST_ASSERT_TRUE(FailAction::Emergency == clu_emergency::after_load_failure(false, false, 0));
}

// SYSTEM.Init without config.txt: rename and reset only with main.lua present (lSystem_ReadConfigTxt).
void test_init_needs_bad_main_decision_table()
{
  TEST_ASSERT_TRUE(clu_emergency::init_needs_bad_main(false, true));
  TEST_ASSERT_FALSE(clu_emergency::init_needs_bad_main(false, false));
  TEST_ASSERT_FALSE(clu_emergency::init_needs_bad_main(true, true));
  TEST_ASSERT_FALSE(clu_emergency::init_needs_bad_main(true, false));
}

// No restart loop: a quick failure renames and restarts; the next start finds no main.lua, its load fails at once
// ("cannot open") and goes to emergency mode without a restart (no main.lua to rename, NEW-16).
void test_failure_restart_then_emergency_no_loop()
{
  bool main_lua = true;
  int restarts = 0;
  for (int boot = 0; boot < 3; ++boot)
  {
    if (clu_emergency::on_load_failure(main_lua, 100) == clu_emergency::FailAction::RenameAndRestart)
    {
      main_lua = false;
      ++restarts;
    }
  }
  TEST_ASSERT_EQUAL_INT(1, restarts);
  TEST_ASSERT_TRUE(clu_emergency::FailAction::Emergency == clu_emergency::on_load_failure(main_lua, 0));
}

// Checks: Init_Task (F-99) removes a:\ERROR_LUA.TXT 1000 ms after the Lua start unless in emergency mode; a load
// error before 1000 ms keeps the history, one at 1000 ms or later comes after the removal.
void test_history_cleared_before_late_error()
{
  TEST_ASSERT_FALSE(clu_emergency::clear_history_before_error(0));
  TEST_ASSERT_FALSE(clu_emergency::clear_history_before_error(999));
  TEST_ASSERT_TRUE(clu_emergency::clear_history_before_error(1000));
  TEST_ASSERT_TRUE(clu_emergency::clear_history_before_error(4999));
}


// EMERGNCY.LUA check of the static engine: the default text in chunks of any size matches; a shorter, longer or
// changed text does not.
void test_default_script_check()
{
  constexpr std::size_t kLen = sizeof clu_emergency::kDefaultScript - 1;
  for (std::size_t chunk : {std::size_t{1}, std::size_t{7}, kLen})
  {
    clu_emergency::DefaultScriptCheck c;
    for (std::size_t at = 0; at < kLen; at += chunk)
    {
      c.feed(clu_emergency::kDefaultScript + at, at + chunk < kLen ? chunk : kLen - at);
    }
    TEST_ASSERT_TRUE(c.matches());
    c.feed("x", 1);
    TEST_ASSERT_FALSE(c.matches());
  }
  clu_emergency::DefaultScriptCheck shorter;
  shorter.feed(clu_emergency::kDefaultScript, kLen - 1);
  TEST_ASSERT_FALSE(shorter.matches());
  clu_emergency::DefaultScriptCheck other;
  other.feed("SYSTEM.Init()\r\n", 15);
  other.feed("print(1)", 8);
  TEST_ASSERT_FALSE(other.matches());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_default_script_is_clu_text);
  RUN_TEST(test_reason_by_file_presence);
  RUN_TEST(test_error_appended_once);
  RUN_TEST(test_format_line_exact_text);
  RUN_TEST(test_ticker_every_two_seconds);
  RUN_TEST(test_ticker_across_clock_wrap);
  RUN_TEST(test_load_failure_action);
  RUN_TEST(test_after_load_failure_read_error_first);
  RUN_TEST(test_history_cleared_before_late_error);
  RUN_TEST(test_init_needs_bad_main_decision_table);
  RUN_TEST(test_failure_restart_then_emergency_no_loop);
  RUN_TEST(test_default_script_check);
  return UNITY_END();
}
