// Grenton screens (lib/ui/grenton_screen): status screen lines, the Secret Key only in the factory
// phase, the irregularity line from the passed fault count (the conditions are tested on the fault model:
// test_fault_eval_clu, the count on test_fault_tracker count_areas), and the snapshot acceptance after a lock
// timeout.
// Run: bash .claude/skills/openclu-coding/test.sh test_grenton_screen

#include <unity.h>

#include <string>

#include "status_view.h"

using grenton_screen::StatusInput;
using grenton_screen::StatusLines;

namespace
{

// A healthy module in the project phase: nothing for the dashboard to list.
StatusInput healthy()
{
  StatusInput in;
  in.running = true;
  in.phase = "project";
  in.ip = "192.168.1.50";
  in.sn = 100000002;
  in.lua = "wczytana";
  in.secret_key = "Ab3$efgh";
  return in;
}

} // namespace

// Unity hook before each test; nothing to prepare.
void setUp() {}
// Unity hook after each test; nothing to clean.
void tearDown() {}

// A healthy module has no irregularity and its lines show the phase, address, SN and Lua state.
void test_healthy_project_lines()
{
  StatusLines out;
  grenton_screen::format_status(healthy(), out, 0);
  TEST_ASSERT_EQUAL_STRING("Faza: projektu", out.phase);
  TEST_ASSERT_EQUAL_STRING("IP: 192.168.1.50", out.ip);
  TEST_ASSERT_EQUAL_STRING("SN: 100000002", out.sn);
  TEST_ASSERT_EQUAL_STRING("", out.secret);
  TEST_ASSERT_EQUAL_STRING("Lua: wczytana", out.lua);
  TEST_ASSERT_EQUAL_STRING("Nieprawidłowości: brak", out.issues);
}

// The Secret Key is shown only in the factory phase; an empty one is reported as not set.
void test_secret_key_only_in_factory_phase()
{
  StatusInput in = healthy();
  in.phase = "factory";
  StatusLines out;
  grenton_screen::format_status(in, out, 0);
  TEST_ASSERT_EQUAL_STRING("Faza: fabryczna", out.phase);
  TEST_ASSERT_EQUAL_STRING("Secret Key: Ab3$efgh", out.secret);
  in.secret_key = "";
  grenton_screen::format_status(in, out, 0);
  TEST_ASSERT_EQUAL_STRING("Secret Key: nie ustawiony", out.secret);
  in.phase = "off";
  grenton_screen::format_status(in, out, 0);
  TEST_ASSERT_EQUAL_STRING("Faza: wyłączona", out.phase);
  TEST_ASSERT_EQUAL_STRING("", out.secret);
  TEST_ASSERT_TRUE(grenton_screen::shows_secret_key("factory"));
  TEST_ASSERT_FALSE(grenton_screen::shows_secret_key("project"));
  TEST_ASSERT_FALSE(grenton_screen::shows_secret_key(nullptr));
}

// Missing address and SN are "brak", not empty; a module that does not run says so.
void test_missing_values_and_not_running()
{
  StatusInput in = healthy();
  in.ip = "0.0.0.0";
  in.sn = 0;
  in.lua = nullptr;
  StatusLines out;
  grenton_screen::format_status(in, out, 0);
  TEST_ASSERT_EQUAL_STRING("IP: brak", out.ip);
  TEST_ASSERT_EQUAL_STRING("SN: brak", out.sn);
  TEST_ASSERT_EQUAL_STRING("Lua: brak danych", out.lua);
  StatusInput off;
  grenton_screen::format_status(off, out, 1);
  TEST_ASSERT_EQUAL_STRING("Emulacja CLU nie działa", out.phase);
  TEST_ASSERT_EQUAL_STRING("Nieprawidłowości: 1 – szczegóły na pulpicie WWW", out.issues);
}

// A Lua text cut at the line size never ends in half a UTF-8 character: 95 bytes of the line hold "Lua: " and 45
// two-byte letters; the 46th would need bytes 95 and 96 and is dropped whole.
void test_lua_line_cut_on_utf8_boundary()
{
  StatusInput in = healthy();
  std::string lua;
  for (int i = 0; i < 60; ++i)
  {
    lua += "\xc5\x82"; // U+0142
  }
  in.lua = lua.c_str();
  StatusLines out;
  grenton_screen::format_status(in, out, 0);
  std::string want = "Lua: ";
  for (int i = 0; i < 45; ++i)
  {
    want += "\xc5\x82";
  }
  TEST_ASSERT_EQUAL_STRING(want.c_str(), out.lua);
}

// The irregularity line shows the passed count of CLU and GATE faults: none, one, many (up to the 16-bit maximum).
void test_issues_line_shows_count()
{
  StatusLines out;
  grenton_screen::format_status(healthy(), out, 0);
  TEST_ASSERT_EQUAL_STRING("Nieprawidłowości: brak", out.issues);
  grenton_screen::format_status(healthy(), out, 1);
  TEST_ASSERT_EQUAL_STRING("Nieprawidłowości: 1 – szczegóły na pulpicie WWW", out.issues);
  grenton_screen::format_status(healthy(), out, 23);
  TEST_ASSERT_EQUAL_STRING("Nieprawidłowości: 23 – szczegóły na pulpicie WWW", out.issues);
  grenton_screen::format_status(healthy(), out, 65535);
  TEST_ASSERT_EQUAL_STRING("Nieprawidłowości: 65535 – szczegóły na pulpicie WWW", out.issues);
}

// A not-running copy after a running one is a lock timeout and is skipped; otherwise accepted.
void test_accept_snapshot()
{
  TEST_ASSERT_FALSE(grenton_screen::accept_snapshot(true, false));
  TEST_ASSERT_TRUE(grenton_screen::accept_snapshot(true, true));
  TEST_ASSERT_TRUE(grenton_screen::accept_snapshot(false, false));
  TEST_ASSERT_TRUE(grenton_screen::accept_snapshot(false, true));
}

// LITE has no Lua: the same line names the project; the default stays "Lua" (Z-902).
void test_static_engine_line_says_project()
{
  grenton_screen::StatusInput in;
  in.running = true;
  in.lua = "wczytany";
  in.static_engine = true;
  grenton_screen::StatusLines out = {};
  grenton_screen::format_status(in, out, 0);
  TEST_ASSERT_EQUAL_STRING("Projekt: wczytany", out.lua);
  in.lua = nullptr;
  grenton_screen::format_status(in, out, 0);
  TEST_ASSERT_EQUAL_STRING("Projekt: brak danych", out.lua);
}

// Runs every test of the suite.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_static_engine_line_says_project);
  RUN_TEST(test_healthy_project_lines);
  RUN_TEST(test_secret_key_only_in_factory_phase);
  RUN_TEST(test_missing_values_and_not_running);
  RUN_TEST(test_issues_line_shows_count);
  RUN_TEST(test_accept_snapshot);
  RUN_TEST(test_lua_line_cut_on_utf8_boundary);
  return UNITY_END();
}
