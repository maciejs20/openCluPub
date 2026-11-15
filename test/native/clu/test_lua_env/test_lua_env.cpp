// Native tests of the CLU Lua environment (compliance section 3.4, 0.1.258): the global ff, the OBJECT table
// functions, OBJECT.equal with the CLU's bug, require on a: then m: with the CLU's not-found text, the 16 event
// vectors of add_event, the SYSTEM.Wait cap outside a coroutine, hook pacing and the module object of a module
// that is not on the panel's module list (F-90, F-91, D-28 to D-31).
// Run: bash .claude/skills/openclu-coding/test.sh test_lua_env

#include "clu_env.h"
#include "clu_number.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "req_eval.h"
#include "../../support/main_lua.h"

#include <unity.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace
{

namespace clu_env = grenton::runtime::clu_env;

// Fake millisecond clock of the host; tests set and advance it.
std::uint32_t g_now_ms = 0;
// Total time the fake host slept.
std::uint32_t g_slept_ms = 0;
// Times (fake clock) at which the pace callback ran.
std::vector<std::uint32_t> g_paces;

// Fake clock: the current time, unchanged by the call.
std::uint32_t still_clock()
{
  return g_now_ms;
}

// Fake clock that moves on by 1 ms at every read, so a busy Lua loop "takes" time.
std::uint32_t ticking_clock()
{
  return ++g_now_ms;
}

// Fake host sleep: moves the clock on by the time asked.
void fake_sleep(std::uint32_t ms)
{
  g_slept_ms += ms;
  g_now_ms += ms;
}

// Fake pace callback: records when it ran.
void fake_pace()
{
  g_paces.push_back(g_now_ms);
}

// Times of the fake watchdog feeds.
std::vector<std::uint32_t> g_feeds;

// Fake watchdog feed of a load: records when it ran.
void fake_feed()
{
  g_feeds.push_back(g_now_ms);
}

// Fake file store of volumes a: and m: (upper-case names as the TFTP store keeps them).
std::map<std::string, std::string> g_files_a;
std::map<std::string, std::string> g_files_m;

// Volume map of `volume`.
std::map<std::string, std::string> &files_of(clu_env::Volume volume)
{
  return volume == clu_env::Volume::M ? g_files_m : g_files_a;
}

// Fake size callback of require: true with the size when the file exists.
bool fake_size(clu_env::Volume volume, const char *name, std::size_t &size, void *)
{
  const auto &files = files_of(volume);
  const auto it = files.find(name);
  if (it == files.end())
  {
    return false;
  }
  size = it->second.size();
  return true;
}

// Fake read callback of require: copies the whole file.
bool fake_read(clu_env::Volume volume, const char *name, char *dst, std::size_t size, void *)
{
  const auto &files = files_of(volume);
  const auto it = files.find(name);
  if (it == files.end() || it->second.size() != size)
  {
    return false;
  }
  std::memcpy(dst, it->second.data(), size);
  return true;
}

// Fake module list: only SN 0x1234 is on it.
bool fake_known(std::uint32_t sn, std::uint32_t, void *)
{
  return sn == 0x1234u;
}

// Evaluates `body` in `vm` and checks a Value answer equal to `expect`.
void expect_eval(grenton::runtime::Vm &vm, const char *body, const char *expect)
{
  char out[2048] = {};
  const grenton::runtime::ReqReply reply = vm.eval(body, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind),
                                body);
  TEST_ASSERT_EQUAL_STRING_MESSAGE(expect, out, body);
}

// Opens `vm` and loads `om` (empty user.lua, no budget); the module list and the files are the fakes.
void load(grenton::runtime::Vm &vm, const char *om)
{
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  vm.set_module_known(&fake_known, nullptr);
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  // The start reads MAIN.LUA, USER.LUA and OM.LUA from the fixture; the fake volumes serve require afterwards.
  vm.set_module_files(&fake_size, &fake_read, nullptr);
}

} // namespace

// Resets the fakes before each test.
void setUp()
{
  g_now_ms = 0;
  g_slept_ms = 0;
  g_paces.clear();
  g_files_a.clear();
  g_files_m.clear();
}

// Nothing to clean after a test.
void tearDown() {}

// ff is the integer 255 in a fresh state, as _lua_predefine_constants (dump:445403).
void test_ff_is_integer_255()
{
  grenton::runtime::Vm vm;
  load(vm, "x = 1\n");
  expect_eval(vm, "ff", "255");
  expect_eval(vm, "math.type(ff)", "integer");
  TEST_ASSERT_EQUAL_INT64(255, clu_env::kFfValue);
}

// OBJECT has exactly the six functions of lbase_libs (dump:31324).
void test_object_table_has_six_functions()
{
  grenton::runtime::Vm vm;
  load(vm, "x = 1\n");
  expect_eval(vm, "(function() local n = 0 for _ in pairs(OBJECT) do n = n + 1 end return n end)()", "6");
  expect_eval(vm,
              "type(OBJECT.new) .. type(OBJECT.get) .. type(OBJECT.set) .. type(OBJECT.execute) .. "
              "type(OBJECT.add_event) .. type(OBJECT.equal)",
              "functionfunctionfunctionfunctionfunctionfunction");
}

// OBJECT.get/set/execute/add_event with the object as argument 1 act like the methods.
void test_object_table_calls_act_like_methods()
{
  grenton::runtime::Vm vm;
  load(vm,
       "TIM = OBJECT:new(6, \"TIM1\")\n"
       "started = 0\n"
       "function OnStart() started = started + 1 end\n");
  expect_eval(vm, "OBJECT.add_event(TIM, 1, OnStart)", "nil");
  expect_eval(vm, "OBJECT.set(TIM, 0, 200)", "nil");
  expect_eval(vm, "OBJECT.get(TIM, 0)", "200");
  expect_eval(vm, "OBJECT.get(TIM, 0) == TIM:get(0)", "true");
  expect_eval(vm, "OBJECT.execute(TIM, 0)", "nil");
  expect_eval(vm, "started", "1");
  expect_eval(vm, "OBJECT.get(TIM, 99)", "nil");
  expect_eval(vm, "OBJECT.execute(TIM, 99)", "nil");
}

// OBJECT.equal and obj:equal are always true: lBaseClass_Equal reads argument 1 twice (dump:271773).
void test_equal_is_always_true_like_the_clu()
{
  grenton::runtime::Vm vm;
  load(vm,
       "A = OBJECT:new(6, \"TIM1\")\n"
       "B = OBJECT:new(6, \"TIM2\")\n");
  expect_eval(vm, "OBJECT.equal(A, A)", "true");
  expect_eval(vm, "OBJECT.equal(A, B)", "true");
  expect_eval(vm, "A:equal(B)", "true");
  expect_eval(vm, "OBJECT.equal(1, 2)", "true");
  expect_eval(vm, "OBJECT.equal()", "true");
  expect_eval(vm, "A == B", "false");
}

// add_event on vector 15 is kept and raised; 16 and 255 give nil and keep nothing (lBaseClass_AddEventHandler).
void test_event_vector_16_and_above_is_nil()
{
  grenton::runtime::Vm vm;
  load(vm,
       "TIM = OBJECT:new(6, \"TIM1\")\n"
       "hits = {}\n"
       "function mk(v) return function() hits[v] = (hits[v] or 0) + 1 end end\n");
  expect_eval(vm, "TIM:add_event(15, mk(15))", "nil");
  expect_eval(vm, "TIM:add_event(16, mk(16))", "nil");
  expect_eval(vm, "TIM:add_event(255, mk(255))", "nil");
  grenton::runtime::raise_event(vm.state(), 0, 15);
  vm.run_events();
  grenton::runtime::raise_event(vm.state(), 0, 16);
  vm.run_events();
  grenton::runtime::raise_event(vm.state(), 0, 255);
  vm.run_events();
  expect_eval(vm, "hits[15]", "1");
  expect_eval(vm, "hits[16]", "nil");
  expect_eval(vm, "hits[255]", "nil");
}

// The vector is the low byte of the integer: 256 + 3 lands on vector 3; -1 is 255, so nil.
void test_event_vector_keeps_the_low_byte()
{
  grenton::runtime::Vm vm;
  load(vm,
       "TIM = OBJECT:new(6, \"TIM1\")\n"
       "hits = 0\n"
       "function h() hits = hits + 1 end\n");
  expect_eval(vm, "TIM:add_event(259, h)", "nil");
  expect_eval(vm, "TIM:add_event(-1, h)", "nil");
  grenton::runtime::raise_event(vm.state(), 0, 3);
  vm.run_events();
  expect_eval(vm, "hits", "1");
}

// A non-function callback gives nil without an error and keeps nothing (dump 0x970e4 `CMP.W R9,#6`).
void test_add_event_non_function_is_nil_without_error()
{
  grenton::runtime::Vm vm;
  load(vm, "TIM = OBJECT:new(6, \"TIM1\")\n");
  expect_eval(vm, "select('#', pcall(TIM.add_event, TIM, 0, 'x'))", "2");
  expect_eval(vm, "(function() local ok, r = pcall(TIM.add_event, TIM, 0, 'x') return ok and r == nil end)()",
              "true");
}

// Six callbacks per vector; a seventh is dropped (L_BASE_REFS_FOR_EVENT).
void test_seventh_callback_on_a_vector_is_dropped()
{
  grenton::runtime::Vm vm;
  load(vm,
       "TIM = OBJECT:new(6, \"TIM1\")\n"
       "hits = 0\n"
       "for i = 1, 7 do TIM:add_event(9, function() hits = hits + 1 end) end\n");
  grenton::runtime::raise_event(vm.state(), 0, 9);
  vm.run_events();
  expect_eval(vm, "hits", "6");
}

// Pure check of the vector decision at the limits.
void test_event_vector_decision_limits()
{
  std::uint8_t v = 0;
  TEST_ASSERT_TRUE(clu_env::event_vector(0, v));
  TEST_ASSERT_TRUE(clu_env::event_vector(15, v));
  TEST_ASSERT_EQUAL_UINT8(15, v);
  TEST_ASSERT_FALSE(clu_env::event_vector(16, v));
  TEST_ASSERT_EQUAL_UINT8(16, v);
  TEST_ASSERT_TRUE(clu_env::event_vector(256, v));
  TEST_ASSERT_EQUAL_UINT8(0, v);
  TEST_ASSERT_FALSE(clu_env::event_vector(-1, v));
  TEST_ASSERT_EQUAL_UINT8(255, v);
}

// Pure check of the index byte (Z-209, N-2): the low byte of any Lua integer.
void test_index_byte_limits()
{
  TEST_ASSERT_EQUAL_UINT8(0, clu_env::index_byte(0));
  TEST_ASSERT_EQUAL_UINT8(255, clu_env::index_byte(255));
  TEST_ASSERT_EQUAL_UINT8(0, clu_env::index_byte(256));
  TEST_ASSERT_EQUAL_UINT8(1, clu_env::index_byte(257));
  TEST_ASSERT_EQUAL_UINT8(6, clu_env::index_byte(262));
  TEST_ASSERT_EQUAL_UINT8(255, clu_env::index_byte(-1));
  TEST_ASSERT_EQUAL_UINT8(6, clu_env::index_byte(-250));
}

// OBJECT:new keeps the low byte of the class (262 and -250 build Timers); get / set / execute keep the low byte of
// the index in every class (get(257) is get(1), execute(256) is execute(0)).
void test_class_and_index_wrap_to_a_byte()
{
  grenton::runtime::Vm vm;
  load(vm, "T1 = OBJECT:new(262, \"T1\")\nT2 = OBJECT:new(-250, \"T2\")\nT1:set(256, 1500)\n");
  expect_eval(vm, "T1:get(0)", "1500");
  expect_eval(vm, "T1:get(256)", "1500");
  expect_eval(vm, "T2:get(512)", "0");
  expect_eval(vm, "T1:execute(256)", "nil");
  expect_eval(vm, "T1:get(2)", "1");
  expect_eval(vm, "T1:get(258)", "1");
}

// package.path is the CLU path with m: after a:, cpath the CLU's.
void test_package_paths()
{
  grenton::runtime::Vm vm;
  load(vm, "x = 1\n");
  expect_eval(vm, "package.path",
              "a:\\?.lua;a:\\?/init.lua;a:\\?.lua;a:\\?/init.lua;m:\\?.lua;m:\\?/init.lua;./?.lua;./?/init.lua");
  expect_eval(vm, "package.cpath", "a:\\?.so;a:\\loadall.so;./?.so");
}

// require finds a module on a:, then on m:; a: wins when both have it; the loader gets the file name.
void test_require_searches_a_then_m()
{
  g_files_a["LIB.LUA"] = "return { v = 'a-lib' }";
  g_files_a["BOTH.LUA"] = "return 'from a'";
  g_files_m["BOTH.LUA"] = "return 'from m'";
  g_files_m["MLIB.LUA"] = "return { v = 'm-lib' }";
  g_files_a["WHERE.LUA"] = "return (select(2, ...))";
  grenton::runtime::Vm vm;
  load(vm, "x = 1\n");
  expect_eval(vm, "require('lib').v", "a-lib");
  expect_eval(vm, "require('mlib').v", "m-lib");
  expect_eval(vm, "require('both')", "from a");
  expect_eval(vm, "require('where')", "a:\\where.lua");
}

// A module missing everywhere raises the CLU's text: preload, every path template, then the C searchers.
void test_require_not_found_text()
{
  grenton::runtime::Vm vm;
  load(vm, "x = 1\n");
  expect_eval(vm, "select(2, pcall(require, 'nope'))",
              "module 'nope' not found:"
              "\n\tno field package.preload['nope']"
              "\n\tno file 'a:\\nope.lua'"
              "\n\tno file 'a:\\nope/init.lua'"
              "\n\tno file 'a:\\nope.lua'"
              "\n\tno file 'a:\\nope/init.lua'"
              "\n\tno file 'm:\\nope.lua'"
              "\n\tno file 'm:\\nope/init.lua'"
              "\n\tno file './nope.lua'"
              "\n\tno file './nope/init.lua'"
              "\n\tno file 'a:\\nope.so'"
              "\n\tno file 'a:\\loadall.so'"
              "\n\tno file './nope.so'");
}

// A syntax error in a found module raises the checkload text with the file name.
void test_require_syntax_error_names_the_file()
{
  g_files_m["BAD.LUA"] = "return +";
  grenton::runtime::Vm vm;
  load(vm, "x = 1\n");
  expect_eval(vm,
              "((select(2, pcall(require, 'bad'))):find(\"error loading module 'bad' from file 'm:\\\\bad.lua':\\n\\t"
              "m:\\\\bad.lua:1: \", 1, true))",
              "1");
}

// File names of the path on the panel volumes: upper case, flat, fitting the buffer.
void test_module_file_names()
{
  clu_env::Volume volume = clu_env::Volume::M;
  char name[8] = {};
  TEST_ASSERT_TRUE(clu_env::module_file("a:\\lib.lua", volume, name, sizeof name));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(clu_env::Volume::A), static_cast<int>(volume));
  TEST_ASSERT_EQUAL_STRING("LIB.LUA", name);
  TEST_ASSERT_TRUE(clu_env::module_file("m:\\x.lua", volume, name, sizeof name));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(clu_env::Volume::M), static_cast<int>(volume));
  TEST_ASSERT_EQUAL_STRING("X.LUA", name);
  TEST_ASSERT_FALSE(clu_env::module_file("./x.lua", volume, name, sizeof name));
  TEST_ASSERT_FALSE(clu_env::module_file("a:\\", volume, name, sizeof name));
  TEST_ASSERT_FALSE(clu_env::module_file("a:\\x/init.lua", volume, name, sizeof name));
  TEST_ASSERT_FALSE(clu_env::module_file("c:\\x.lua", volume, name, sizeof name));
  // 7 characters fit an 8-byte buffer, 8 do not.
  TEST_ASSERT_TRUE(clu_env::module_file("a:\\abc.lua", volume, name, sizeof name));
  TEST_ASSERT_FALSE(clu_env::module_file("a:\\abcd.lua", volume, name, sizeof name));
}

// Wait plan: nothing for <= 0, the time up to the cap, the cap above it.
void test_wait_plan_limits()
{
  TEST_ASSERT_EQUAL_UINT32(0, clu_env::plan_wait(-1, 30000).sleep_ms);
  TEST_ASSERT_EQUAL_UINT32(0, clu_env::plan_wait(0, 30000).sleep_ms);
  TEST_ASSERT_EQUAL_UINT32(30000, clu_env::plan_wait(30000, 30000).sleep_ms);
  TEST_ASSERT_FALSE(clu_env::plan_wait(30000, 30000).shortened);
  TEST_ASSERT_EQUAL_UINT32(30000, clu_env::plan_wait(30001, 30000).sleep_ms);
  TEST_ASSERT_TRUE(clu_env::plan_wait(30001, 30000).shortened);
}

// SYSTEM.Wait outside a coroutine blocks up to the 30 s cap; the sleep does not count against the req: budget.
void test_wait_outside_coroutine_blocks_up_to_30_s()
{
  grenton::runtime::Vm vm;
  load(vm, "x = 1\n");
  vm.set_host(&still_clock, &fake_sleep, 30000);
  char out[16] = {};
  // gsub cannot yield, so Wait blocks in the host; the req: budget is 1000 ms.
  auto reply = vm.eval("(string.gsub('a', '.', function() SYSTEM.Wait(30000) for i = 1, 3000 do end return 'b' end))",
                  out, sizeof out,
                       &still_clock, 1000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("b", out);
  TEST_ASSERT_EQUAL_UINT32(30000, g_slept_ms);
  TEST_ASSERT_FALSE(vm.wait_shortened());
  reply = vm.eval("(string.gsub('a', '.', function() SYSTEM.Wait(30001) for i = 1, 3000 do end return 'b' end))",
                  out, sizeof out,
                  &still_clock, 1000);
  TEST_ASSERT_EQUAL_STRING("b", out);
  TEST_ASSERT_EQUAL_UINT32(60000, g_slept_ms);
  TEST_ASSERT_TRUE(vm.wait_shortened());
}

// A Wait at the top of user.lua does not use up the load budget.
void test_wait_in_load_keeps_the_load_budget()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  vm.set_host(&still_clock, &fake_sleep, 30000);
  const char *user = "SYSTEM.Wait(8000)\nfor i = 1, 5000 do end\nwaited = true\n";
  const char *om = "x = 1\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, user, std::strlen(user), om, std::strlen(om), &still_clock, 5000,
                                              nullptr));
  TEST_ASSERT_EQUAL_UINT32(8000, g_slept_ms);
  expect_eval(vm, "waited", "true");
}

// Pace decision at the period and across the wrap of the clock.
void test_pace_due_limits()
{
  TEST_ASSERT_FALSE(clu_env::pace_due(99, 0, 100));
  TEST_ASSERT_TRUE(clu_env::pace_due(100, 0, 100));
  TEST_ASSERT_FALSE(clu_env::pace_due(5, 0xfffffff0u, 100));
  TEST_ASSERT_TRUE(clu_env::pace_due(84, 0xfffffff0u, 100));
  TEST_ASSERT_FALSE(clu_env::pace_due(1000, 0, 0));
}

// CLU remote session life: 410 ms for a body with ":get(" or "getVar(", 10 ms for any other call.
void test_remote_session_life()
{
  TEST_ASSERT_EQUAL_UINT32(410, clu_env::remote_session_ms("return THE2118:get(3)"));
  TEST_ASSERT_EQUAL_UINT32(410, clu_env::remote_session_ms("return getVar(\"x\")"));
  TEST_ASSERT_EQUAL_UINT32(10, clu_env::remote_session_ms("THE2118:set(3,22.5)"));
  TEST_ASSERT_EQUAL_UINT32(10, clu_env::remote_session_ms("THE2118:get (3)"));
  TEST_ASSERT_EQUAL_UINT32(10, clu_env::remote_session_ms(""));
  TEST_ASSERT_EQUAL_UINT32(10, clu_env::remote_session_ms(nullptr));
}

// A busy load paces the task every 100 ms of running time, never sooner.
void test_busy_load_paces_every_period()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  vm.set_host(&ticking_clock, &fake_sleep, 30000);
  vm.set_pace(&fake_pace, 100);
  const char *om = "local n = 0 for i = 1, 2000000 do n = n + i end\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  TEST_ASSERT_TRUE(g_paces.size() >= 2);
  for (std::size_t i = 1; i < g_paces.size(); ++i)
  {
    TEST_ASSERT_TRUE(g_paces[i] - g_paces[i - 1] >= 100);
  }
}

// A large timer backlog (1000 steps of 100 ms) runs every step and calls the pace callback every 100 ms of
// clock time spent in the catch-up, never sooner, so the host can give the CPU away (D-31).
void test_advance_backlog_paces_every_period()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  vm.set_host(&ticking_clock, &fake_sleep, 30000);
  vm.set_pace(&fake_pace, 100);
  const char *om = "steps = 0\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  g_paces.clear();
  const std::uint32_t start = g_now_ms;
  TEST_ASSERT_EQUAL_UINT32(1000, vm.advance(start + 100000));
  const std::uint32_t spent = g_now_ms - start;
  TEST_ASSERT_TRUE(spent >= 1000);
  // Every tick is a host step that reads this 1 ms-per-read clock for its slice deadline, so one timer step costs
  // about 25 ms here and a pace can come up to one step after its period: at least one pace per two periods.
  TEST_ASSERT_TRUE(g_paces.size() >= spent / 200);
  TEST_ASSERT_TRUE(g_paces[0] - start >= 100);
  for (std::size_t i = 1; i < g_paces.size(); ++i)
  {
    TEST_ASSERT_TRUE(g_paces[i] - g_paces[i - 1] >= 100);
  }
  // Nothing left to catch up: no step, no pace.
  g_paces.clear();
  TEST_ASSERT_EQUAL_UINT32(0, vm.advance(start + 100050));
  TEST_ASSERT_EQUAL_UINT32(0, static_cast<std::uint32_t>(g_paces.size()));
}

// A time read before the load stamped the timers (reload inside the loop pass) is no backlog: no step runs,
// the clock difference must not wrap to 43 million steps; the next later time catches up normally.
void test_advance_time_before_stamp_is_no_backlog()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  g_now_ms = 5000;
  const std::uint32_t before_load = g_now_ms;
  vm.set_host(&ticking_clock, &fake_sleep, 30000);
  const char *om = "steps = 0\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  TEST_ASSERT_TRUE(g_now_ms > before_load);
  TEST_ASSERT_EQUAL_UINT32(0, vm.advance(before_load));
  TEST_ASSERT_EQUAL_UINT32(3, vm.advance(g_now_ms + 300));
}

// An event coroutine may run 7 s of clock time under a 10 s slice and is paced meanwhile.
void test_event_runs_past_5_s_under_10_s_slice()
{
  grenton::runtime::Vm vm;
  load(vm,
       "TIM = OBJECT:new(6, \"TIM1\")\n"
       "done = false\n"
       "function busy() local n = 0 for i = 1, 1500000 do n = n + i end done = true end\n"
       "TIM:add_event(4, busy)\n");
  vm.set_host(&ticking_clock, &fake_sleep, 30000);
  vm.set_slice_limit(10000);
  vm.set_pace(&fake_pace, 100);
  const std::uint32_t start = g_now_ms;
  grenton::runtime::raise_event(vm.state(), 0, 4);
  vm.run_events();
  TEST_ASSERT_TRUE(g_now_ms - start > 5000);
  TEST_ASSERT_TRUE(g_now_ms - start < 10000);
  TEST_ASSERT_EQUAL_UINT32(0, vm.slice_timeouts());
  TEST_ASSERT_TRUE(g_paces.size() >= 40);
  vm.set_host(&still_clock, &fake_sleep, 30000);
  expect_eval(vm, "done", "true");
}

// A script that catches the slice limit in a pcall loop: the hook stops pacing (and so feeding the watchdog) as soon
// as the deadline has passed, so the task watchdog ends the run. The loop is bounded only so the test ends.
void test_pcall_loop_past_the_slice_is_not_paced()
{
  grenton::runtime::Vm vm;
  load(vm,
       "TIM = OBJECT:new(6, \"TIM1\")\n"
       "caught = 0\n"
       "function f() local n = 0 for i = 1, 400 do n = n + i end end\n"
       "function busy()\n"
       "  for k = 1, 5000 do if not pcall(f) then caught = caught + 1 end end\n"
       "end\n"
       "TIM:add_event(4, busy)\n");
  vm.set_host(&ticking_clock, &fake_sleep, 30000);
  vm.set_slice_limit(500);
  vm.set_pace(&fake_pace, 100);
  g_paces.clear();
  const std::uint32_t start = g_now_ms;
  grenton::runtime::raise_event(vm.state(), 0, 4);
  vm.run_events();
  TEST_ASSERT_TRUE(g_paces.size() >= 2);
  // The hook reads the clock while it decides, so a pace may land a couple of milliseconds around the deadline.
  TEST_ASSERT_TRUE(g_paces.back() - start <= 510);
  TEST_ASSERT_TRUE(g_now_ms - start > 1000);
  vm.set_host(&still_clock, &fake_sleep, 30000);
  expect_eval(vm, "caught > 0", "true");
}

// The load budget behaves the same: a pcall loop past the budget gets no more watchdog feeds.
void test_pcall_loop_past_the_load_budget_is_not_fed()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  vm.set_host(&ticking_clock, &fake_sleep, 30000);
  g_feeds.clear();
  const std::uint32_t start = g_now_ms;
  const char *om =
      "function f() local n = 0 for i = 1, 400 do n = n + i end end\n"
      "for k = 1, 5000 do pcall(f) end\n";
  test_support::load_scripts(vm, "", 0, om, std::strlen(om), &ticking_clock, 500, &fake_feed);
  TEST_ASSERT_TRUE(g_feeds.size() >= 2);
  TEST_ASSERT_TRUE(g_feeds.back() - start <= 510);
  TEST_ASSERT_TRUE(g_now_ms - start > 1000);
}

// A plain endless loop still ends at the slice and is counted.
void test_plain_loop_ends_at_the_slice_and_counts()
{
  grenton::runtime::Vm vm;
  load(vm,
       "TIM = OBJECT:new(6, \"TIM1\")\n"
       "function busy() while true do end end\n"
       "TIM:add_event(4, busy)\n");
  vm.set_host(&ticking_clock, &fake_sleep, 30000);
  vm.set_slice_limit(500);
  const std::uint32_t start = g_now_ms;
  grenton::runtime::raise_event(vm.state(), 0, 4);
  vm.run_events();
  TEST_ASSERT_TRUE(g_now_ms - start >= 500);
  TEST_ASSERT_EQUAL_UINT32(1, vm.slice_timeouts());
}

// A module off the panel's list is a real object like on the CLU: Connected false, no methods, counted.
void test_module_off_the_list_is_a_clu_object()
{
  grenton::runtime::Vm vm;
  load(vm,
       "ON = OBJECT:new(2, 0x1234, 0x1e, \"1234\")\n"
       "OFF = OBJECT:new(2, 0x9999, 0x1e, \"9999\")\n"
       "hits = 0\n");
  expect_eval(vm, "type(OFF)", "userdata");
  expect_eval(vm, "ON:get(0)", "true");
  expect_eval(vm, "OFF:get(0)", "false");
  expect_eval(vm, "OFF:set(0, true)", "nil");
  expect_eval(vm, "OFF:get(0)", "false");
  expect_eval(vm, "OFF:get(1)", "nil");
  expect_eval(vm, "OFF:execute(0)", "nil");
  expect_eval(vm, "OFF:add_event(0, function() hits = hits + 1 end)", "nil");
  TEST_ASSERT_EQUAL_INT(0, vm.stub_count());
  TEST_ASSERT_EQUAL_INT(1, vm.missing_modules());
  TEST_ASSERT_EQUAL_STRING("moduły spoza listy 1", vm.load_diag());
}

// Module pools: 66 TF-Bus, 160 1-Wire (0xFF), 128 DALI gear (0x28); one more gives nil; a reload starts again.
void test_module_pools_fill_like_the_clu()
{
  grenton::runtime::Vm vm;
  load(vm,
       "t, o, d = {}, {}, {}\n"
       "for i = 1, 67 do t[i] = OBJECT:new(2, i, 0x1e, 'x') end\n"
       "for i = 1, 161 do o[i] = OBJECT:new(2, 1000 + i, 0xff, 'x') end\n"
       "for i = 1, 129 do d[i] = OBJECT:new(2, 2000 + i, 0x28, 'x') end\n");
  expect_eval(vm, "type(t[66]) .. ' ' .. type(t[67])", "userdata nil");
  expect_eval(vm, "type(o[160]) .. ' ' .. type(o[161])", "userdata nil");
  expect_eval(vm, "type(d[128]) .. ' ' .. type(d[129])", "userdata nil");
  const char *om = "m = OBJECT:new(2, 5, 0x1e, 'x')\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  expect_eval(vm, "type(m)", "userdata");
  TEST_ASSERT_EQUAL_INT(66, clu_env::pool_capacity(clu_env::ModulePool::TfBus));
  TEST_ASSERT_EQUAL_INT(160, clu_env::pool_capacity(clu_env::module_pool(0xff)));
  TEST_ASSERT_EQUAL_INT(128, clu_env::pool_capacity(clu_env::module_pool(0x28)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(clu_env::ModulePool::TfBus), static_cast<int>(clu_env::module_pool(0x1ff)));
}

// Dashboard text of a load in all four cases.
void test_load_diag_text()
{
  char out[48] = {};
  clu_env::format_load_diag(out, sizeof out, 0, 0);
  TEST_ASSERT_EQUAL_STRING("", out);
  clu_env::format_load_diag(out, sizeof out, 3, 0);
  TEST_ASSERT_EQUAL_STRING("zaślepki 3", out);
  clu_env::format_load_diag(out, sizeof out, 0, 2);
  TEST_ASSERT_EQUAL_STRING("moduły spoza listy 2", out);
  clu_env::format_load_diag(out, sizeof out, 3, 2);
  TEST_ASSERT_EQUAL_STRING("zaślepki 3, spoza listy 2", out);
  // The longest text (all 400 slots stubs, all three module pools full) leaves room for "; Wait skrócone".
  clu_env::format_load_diag(out, sizeof out, 400, 354);
  TEST_ASSERT_EQUAL_STRING("zaślepki 400, spoza listy 354", out);
  TEST_ASSERT_TRUE(std::strlen(out) <= 31);
}

// clu_d2ulz converts like __aeabi_d2ulz: truncation, negative and NaN give 0, 2^64 and above saturate.
void test_clu_d2ulz_saturates_like_the_clu()
{
  using grenton::runtime::clu_d2ulz;
  TEST_ASSERT_TRUE(clu_d2ulz(-1.0) == 0u);
  TEST_ASSERT_TRUE(clu_d2ulz(std::nan("")) == 0u);
  TEST_ASSERT_TRUE(clu_d2ulz(255.9) == 255u);
  TEST_ASSERT_TRUE(clu_d2ulz(1e30) == UINT64_MAX);
  TEST_ASSERT_TRUE(clu_d2ulz(40.0) == 40u);
}

// deadline_after wraps on the 32-bit clock and never returns 0 ("no deadline").
void test_deadline_after_skips_zero()
{
  TEST_ASSERT_EQUAL_UINT32(15u, clu_env::deadline_after(5u, 10u));
  TEST_ASSERT_EQUAL_UINT32(1u, clu_env::deadline_after(0xFFFFFFF0u, 0x10u));
  TEST_ASSERT_EQUAL_UINT32(1u, clu_env::deadline_after(0xFFFFFFFFu, 1u));
  TEST_ASSERT_EQUAL_UINT32(1u, clu_env::deadline_after(0xFFFFFFFFu, 2u));
}

// Test runner.
int main()
{
  if (!test_support::register_all_classes())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_ff_is_integer_255);
  RUN_TEST(test_clu_d2ulz_saturates_like_the_clu);
  RUN_TEST(test_deadline_after_skips_zero);
  RUN_TEST(test_object_table_has_six_functions);
  RUN_TEST(test_object_table_calls_act_like_methods);
  RUN_TEST(test_equal_is_always_true_like_the_clu);
  RUN_TEST(test_event_vector_16_and_above_is_nil);
  RUN_TEST(test_event_vector_keeps_the_low_byte);
  RUN_TEST(test_add_event_non_function_is_nil_without_error);
  RUN_TEST(test_seventh_callback_on_a_vector_is_dropped);
  RUN_TEST(test_event_vector_decision_limits);
  RUN_TEST(test_index_byte_limits);
  RUN_TEST(test_class_and_index_wrap_to_a_byte);
  RUN_TEST(test_package_paths);
  RUN_TEST(test_require_searches_a_then_m);
  RUN_TEST(test_require_not_found_text);
  RUN_TEST(test_require_syntax_error_names_the_file);
  RUN_TEST(test_module_file_names);
  RUN_TEST(test_wait_plan_limits);
  RUN_TEST(test_wait_outside_coroutine_blocks_up_to_30_s);
  RUN_TEST(test_wait_in_load_keeps_the_load_budget);
  RUN_TEST(test_pace_due_limits);
  RUN_TEST(test_busy_load_paces_every_period);
  RUN_TEST(test_pcall_loop_past_the_slice_is_not_paced);
  RUN_TEST(test_pcall_loop_past_the_load_budget_is_not_fed);
  RUN_TEST(test_plain_loop_ends_at_the_slice_and_counts);
  RUN_TEST(test_remote_session_life);
  RUN_TEST(test_advance_backlog_paces_every_period);
  RUN_TEST(test_advance_time_before_stamp_is_no_backlog);
  RUN_TEST(test_event_runs_past_5_s_under_10_s_slice);
  RUN_TEST(test_module_off_the_list_is_a_clu_object);
  RUN_TEST(test_module_pools_fill_like_the_clu);
  RUN_TEST(test_load_diag_text);
  return UNITY_END();
}
