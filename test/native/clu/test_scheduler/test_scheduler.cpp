// Purpose: native tests of the Scheduler / Harmonogram object (class 16) through Lua: defaults, Data set codes,
// events and state changes, Value and Min/Max, the 10 s timer, the pool of 64 shared with the hidden Scheduler
// of the Thermostat, and the persisted Data record (first-update rule).
// Run: bash .claude/skills/openclu-coding/test.sh test_scheduler

#include "class_catalog.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "req_eval.h"
#include "../../support/main_lua.h"

#include "object_settings/settings_usr.h"
#include "object_table.h"
#include "scheduler/scheduler.h"
#include "../../support/md5_ref.h"
#include "../../support/settings_file.h"

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{

grenton::runtime::Vm g_vm;
// Seconds since start for the CLU clock (from 1970, Thursday 00:00 UTC: week position 384).
std::uint32_t g_uptime_s = 0;

// Uptime hook of the test Vm.
std::uint32_t test_uptime()
{
  return g_uptime_s;
}

// Builds a 1350-character Data string of pairs `pair` and the tail `tail`.
std::string data_of(const char *pair, const char *tail)
{
  std::string data;
  for (int k = 0; k < 672; ++k)
  {
    data += pair;
  }
  data += tail;
  return data;
}

// Loads `om` as om.lua; fails the test when the load fails.
void load(const std::string &om)
{
  TEST_ASSERT_TRUE(test_support::load_scripts(g_vm, nullptr, 0, om.c_str(), om.size(), nullptr, 0, nullptr));
  // The first advance only arms the plugin ticks.
  g_vm.advance(0);
}

// Evaluates `expr` and returns the answer text (the test fails on a Lua error).
std::string eval(const std::string &expr)
{
  char out[256] = {};
  const grenton::runtime::ReqReply reply = g_vm.eval(expr, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  return out;
}

// Runs `steps` plugin ticks of 100 ms after the time `from_ms`; returns the new time.
std::uint32_t ticks(std::uint32_t from_ms, int steps)
{
  const std::uint32_t to = from_ms + static_cast<std::uint32_t>(steps) * 100u;
  g_vm.advance(to);
  return to;
}

// Lua script part that counts the events of SCH and keeps the last OnHarmonogram argument.
const char *kCounters = "on_h, on_s, on_p, h_arg = 0, 0, 0, nil\n"
                        "SCH:add_event(0, function(s, a) on_h = on_h + 1 h_arg = a[1] end)\n"
                        "SCH:add_event(1, function() on_s = on_s + 1 end)\n"
                        "SCH:add_event(2, function() on_p = on_p + 1 end)\n";

} // namespace

// Unity hook: a fresh clock and no a:\\SETTINGS.USR before each test.
void setUp()
{
  g_uptime_s = 0;
  test_support::erase_settings();
}

// Unity hook after each test.
void tearDown()
{
}

// New Scheduler: Data "", State 1 (RUNNING without OnStart), Value NaN (H-7), Min / Max 0.0 floats.
void test_scheduler_defaults()
{
  load(std::string("SCH = OBJECT:new(16, \"SCH1\")\n") + kCounters);
  TEST_ASSERT_EQUAL_STRING("", eval("SCH:get(0)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("SCH:get(1)").c_str());
  TEST_ASSERT_EQUAL_STRING("true", eval("(function() local v = SCH:get(2) return v ~= v end)()").c_str());
  TEST_ASSERT_EQUAL_STRING("0.0", eval("tostring(SCH:get(3))").c_str());
  TEST_ASSERT_EQUAL_STRING("0.0", eval("tostring(SCH:get(4))").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("on_s").c_str());
}

// Data of a wrong length: integer 101, STOPPED with one OnStop; a second one raises no second OnStop.
void test_scheduler_data_length_code()
{
  load(std::string("SCH = OBJECT:new(16, \"SCH1\")\n") + kCounters);
  TEST_ASSERT_EQUAL_STRING("integer 101",
                           eval("(function() local r = SCH:set(0, 'abc') return math.type(r) .. ' ' .. r end)()")
                               .c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("SCH:get(1)").c_str());
  TEST_ASSERT_EQUAL_STRING("101", eval("SCH:set(0, 'abc')").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("on_p").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("SCH:get(2)").c_str());
}

// Valid Data: nil, OnHarmonogram with the raw slot value 5833, Value = 5833 / 270 as a float.
void test_scheduler_data_valid_value()
{
  const std::string data = data_of("#/", "+00:30");
  load(std::string("SCH = OBJECT:new(16, \"SCH1\")\n") + kCounters);
  TEST_ASSERT_EQUAL_STRING("nil", eval("SCH:set(0, '" + data + "')").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("on_h").c_str());
  TEST_ASSERT_EQUAL_STRING("5833", eval("h_arg").c_str());
  char expected[32];
  std::snprintf(expected, sizeof expected, "%.9g", static_cast<double>(static_cast<float>(5833.0 / 270.0)));
  TEST_ASSERT_EQUAL_STRING(expected, eval("string.format('%.9g', SCH:get(2))").c_str());
  TEST_ASSERT_EQUAL_STRING("true", eval("SCH:get(0) == '" + data + "'").c_str());
}

// Parse error: code 2001 + pair, STOPPED; a later valid Data (not the first update) starts again with OnStart.
void test_scheduler_parse_error_then_restart()
{
  std::string bad = data_of("#/", "+00:30");
  bad[4] = '"';
  const std::string good = data_of("#/", "+00:30");
  load(std::string("SCH = OBJECT:new(16, \"SCH1\")\n") + kCounters);
  TEST_ASSERT_EQUAL_STRING("2003", eval("SCH:set(0, '" + bad + "')").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("SCH:get(1)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("on_p").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("SCH:set(0, '" + good + "')").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("SCH:get(1)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("on_s").c_str());
}

// Stop is already an update (set_state stores the record), so the following first Data restarts the Scheduler.
void test_scheduler_stop_then_data_starts()
{
  const std::string good = data_of("#/", "+00:30");
  load(std::string("SCH = OBJECT:new(16, \"SCH1\")\n") + kCounters);
  eval("SCH:execute(1)");
  TEST_ASSERT_EQUAL_STRING("nil", eval("SCH:set(0, '" + good + "')").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("SCH:get(1)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("on_s").c_str());
}

// A record restored with state STOPPED on the first Data keeps the Scheduler stopped (no start on the first
// update), without events.
void test_scheduler_restored_stopped_stays_stopped()
{
  const std::string good = data_of("#/", "+00:30");
  const std::string om =
      std::string("SCH = OBJECT:new(16, \"SCH1\")\n") + kCounters + "SCH:set(0, '" + good + "')\n";
  load(om);
  eval("SCH:execute(1)");
  TEST_ASSERT_TRUE(test_support::flush_settings());
  test_support::restore_settings();
  load(om);
  TEST_ASSERT_EQUAL_STRING("0", eval("SCH:get(1)").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("on_p").c_str());
  TEST_ASSERT_EQUAL_STRING("0", eval("on_s").c_str());
}

// Start / Stop raise their events only on a change; State and Value sets are ignored.
void test_scheduler_start_stop_events_on_change()
{
  load(std::string("SCH = OBJECT:new(16, \"SCH1\")\n") + kCounters);
  eval("SCH:execute(0)");
  TEST_ASSERT_EQUAL_STRING("0", eval("on_s").c_str());
  eval("SCH:execute(1)");
  eval("SCH:execute(1)");
  TEST_ASSERT_EQUAL_STRING("1", eval("on_p").c_str());
  eval("SCH:execute(0)");
  TEST_ASSERT_EQUAL_STRING("1", eval("on_s").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval("SCH:set(1, 0)").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval("SCH:get(1)").c_str());
}

// Min / Max take a float; a non-number is a Lua error.
void test_scheduler_min_max_float()
{
  load("SCH = OBJECT:new(16, \"SCH1\")\n");
  TEST_ASSERT_EQUAL_STRING("nil", eval("SCH:set(3, 0.1)").c_str());
  char expected[32];
  std::snprintf(expected, sizeof expected, "%.17g", static_cast<double>(0.1f));
  TEST_ASSERT_EQUAL_STRING(expected, eval("string.format('%.17g', SCH:get(3))").c_str());
  eval("SCH:set(4, 30)");
  TEST_ASSERT_EQUAL_STRING("30.0", eval("tostring(SCH:get(4))").c_str());
  char out[64] = {};
  const grenton::runtime::ReqReply reply = g_vm.eval("SCH:set(3, 'x')", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError), static_cast<int>(reply.kind));
}

// 10 s timer: the first tick after creation fires OnHarmonogram (CURPOS was position - 1); a second tick in
// the same 15 minutes does not; the next 15-minute slot does.
void test_scheduler_timer_fires_on_position_change()
{
  load(std::string("SCH = OBJECT:new(16, \"SCH1\")\n") + kCounters);
  std::uint32_t now = ticks(0, 99);
  TEST_ASSERT_EQUAL_STRING("0", eval("on_h").c_str());
  now = ticks(now, 1);
  TEST_ASSERT_EQUAL_STRING("1", eval("on_h").c_str());
  now = ticks(now, 100);
  TEST_ASSERT_EQUAL_STRING("1", eval("on_h").c_str());
  g_uptime_s = 15 * 60;
  ticks(now, 100);
  TEST_ASSERT_EQUAL_STRING("2", eval("on_h").c_str());
}

// Pool of 64: the 65th OBJECT:new(16) is nil; a thermostat's hidden Scheduler takes a place too.
void test_scheduler_pool_limit_with_hidden()
{
  std::string om;
  for (int i = 1; i <= 64; ++i)
  {
    om += "S" + std::to_string(i) + " = OBJECT:new(16, \"SCH" + std::to_string(i) + "\")\n";
  }
  om += "S65 = OBJECT:new(16, \"SCH65\")\n";
  load(om);
  TEST_ASSERT_EQUAL_STRING("false", eval("S64 == nil").c_str());
  TEST_ASSERT_EQUAL_STRING("true", eval("S65 == nil").c_str());
  std::string om2 = "THE = OBJECT:new(18, \"THE1\")\nTHE:get(10)\n";
  for (int i = 1; i <= 64; ++i)
  {
    om2 += "S" + std::to_string(i) + " = OBJECT:new(16, \"SCH" + std::to_string(i) + "\")\n";
  }
  load(om2);
  TEST_ASSERT_EQUAL_STRING("false", eval("S63 == nil").c_str());
  TEST_ASSERT_EQUAL_STRING("true", eval("S64 == nil").c_str());
}

// Memory on demand: no Scheduler, no block; each one a block (plus the index); a reload frees them.
void test_scheduler_memory_on_demand()
{
  load("X = 1\n");
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
  load("A = OBJECT:new(16, \"SCH1\")\nB = OBJECT:new(16, \"SCH2\")\n");
  TEST_ASSERT_EQUAL_size_t(3, object_table::live_blocks());
  load("X = 1\n");
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
}

// HARM record of a:\\SETTINGS.USR (type 0x10, id = pool index, 1368 data bytes): the first Data stores it; a
// runtime Data change updates it; after a restart the same om.lua Data restores the runtime Data (hash of the first
// update matches).
void test_scheduler_record_restores_runtime_data()
{
  const std::string d1 = data_of("#/", "+00:30");
  const std::string d2 = data_of("00", "+01*01");
  const std::string om = "SCH = OBJECT:new(16, \"SCH1\")\nSCH:set(0, '" + d1 + "')\n";
  load(om);
  TEST_ASSERT_TRUE(clu_objects::object_settings::pending());
  eval("SCH:set(0, '" + d2 + "')");
  TEST_ASSERT_TRUE(test_support::flush_settings());
  const std::vector<std::uint8_t> &file = test_support::settings_bytes();
  TEST_ASSERT_EQUAL_size_t(24 + 1368, file.size());
  TEST_ASSERT_EQUAL_UINT8(0x10, file[8]);
  TEST_ASSERT_EQUAL_INT(0, std::memcmp(file.data() + 24 + 16, d2.data(), d2.size()));
  TEST_ASSERT_FALSE(clu_objects::object_settings::pending());
  test_support::restore_settings();
  load(om);
  TEST_ASSERT_EQUAL_STRING("true", eval("SCH:get(0) == '" + d2 + "'").c_str());
  TEST_ASSERT_EQUAL_STRING("1.0", eval("tostring(SCH:get(2))").c_str());
}

// Persistence merge: a changed om.lua Data (new hash) wins over the record and replaces it.
void test_scheduler_record_new_project_wins()
{
  const std::string d1 = data_of("#/", "+00:30");
  const std::string d2 = data_of("00", "+01*01");
  load("SCH = OBJECT:new(16, \"SCH1\")\nSCH:set(0, '" + d1 + "')\n");
  TEST_ASSERT_TRUE(test_support::flush_settings());
  test_support::restore_settings();
  load("SCH = OBJECT:new(16, \"SCH1\")\nSCH:set(0, '" + d2 + "')\n");
  TEST_ASSERT_EQUAL_STRING("true", eval("SCH:get(0) == '" + d2 + "'").c_str());
  TEST_ASSERT_TRUE(clu_objects::object_settings::pending());
}

// Unity test runner.
int main()
{
  setenv("TZ", "UTC0", 1);
  tzset();
  if (!test_support::register_all_classes() || !g_vm.open(nullptr, nullptr))
  {
    return 1;
  }
  g_vm.set_runtime(nullptr, test_uptime, nullptr);
  clu_objects::object_settings::set_md5(&test_support::md5_parts);
  UNITY_BEGIN();
  RUN_TEST(test_scheduler_defaults);
  RUN_TEST(test_scheduler_data_length_code);
  RUN_TEST(test_scheduler_data_valid_value);
  RUN_TEST(test_scheduler_parse_error_then_restart);
  RUN_TEST(test_scheduler_stop_then_data_starts);
  RUN_TEST(test_scheduler_restored_stopped_stays_stopped);
  RUN_TEST(test_scheduler_start_stop_events_on_change);
  RUN_TEST(test_scheduler_min_max_float);
  RUN_TEST(test_scheduler_timer_fires_on_position_change);
  RUN_TEST(test_scheduler_pool_limit_with_hidden);
  RUN_TEST(test_scheduler_memory_on_demand);
  RUN_TEST(test_scheduler_record_restores_runtime_data);
  RUN_TEST(test_scheduler_record_new_project_wins);
  return UNITY_END();
}
