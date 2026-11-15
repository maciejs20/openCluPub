// Start of a project like the CLU Lua_Task (P-20): a:\main.lua as the main job, `require` of user / om from the CLU
// volumes with the loader's second value, loadfile / dofile on the CLU volumes, SYSTEM.Init like l_system_init (one
// nil, OnInit 100 ms later with {3456}, timers unblocked by the init confirmation), the CONFIG.TXT check of
// SYSTEM.Init, the main job seen as the CLU main thread (SYSTEM.Wait blocks, coroutine.isyieldable / running), the
// emergency script chunk name, and the common event queue (FIFO, internal and Lua handlers after the current call).
// Run: bash .claude/skills/openclu-coding/test.sh test_main_lua

#include "req_eval.h"
#include "../../support/main_lua.h"

#include "class_catalog.h"
#include "clu_registry.h"
#include "../../support/registry.h"

#include <unity.h>

#include <cstdint>
#include <cstring>
#include <string>

namespace
{

using grenton::runtime::clu_env::Volume;

std::uint32_t s_clock = 0;
std::uint32_t s_slept = 0;
int s_config_calls = 0;
int s_bad_main_calls = 0;
bool s_config_exists = true;

// Test clock: returns s_clock.
std::uint32_t test_clock()
{
  return s_clock;
}

// Test sleep: moves the clock and records the time slept.
void test_sleep(std::uint32_t ms)
{
  s_slept += ms;
  s_clock += ms;
}

// CONFIG.TXT check stand-in: counts the calls and answers s_config_exists.
bool fake_config_exists(void *)
{
  s_config_calls += 1;
  return s_config_exists;
}

// Bad main stand-in: counts the calls.
void fake_bad_main(void *)
{
  s_bad_main_calls += 1;
}

// Evaluates `body` on `vm` and returns the answer text ("" when not a value).
std::string eval_text(grenton::runtime::Vm &vm, const char *body)
{
  char out[256] = {};
  const grenton::runtime::ReqReply reply = vm.eval(body, out, sizeof out, nullptr, 0);
  if (reply.kind != grenton::runtime::ReqKind::Value)
  {
    return std::string("<") + reply.detail + ">";
  }
  return out;
}

// Opens `vm` with the fixture files cleared and the test clock at 0.
void open_fresh(grenton::runtime::Vm &vm)
{
  test_support::mem_files_clear();
  s_clock = 0;
  s_slept = 0;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
}

// Stores `text` as a:\<name> in the fixture.
void put_a(const char *name, const char *text)
{
  test_support::mem_put(Volume::A, name, text, std::strlen(text));
}

} // namespace

void setUp() {}
void tearDown() {}

// The production main.lua starts the project: checkAlive() is the function of main.lua.
void test_prod_main_lua_starts_and_defines_check_alive()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  const char *om = "CLU = OBJECT:new(0, 1, \"CLU\")\nx = 5\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "u = 1\n", 6, om, std::strlen(om)));
  TEST_ASSERT_TRUE(vm.scripts_loaded());
  TEST_ASSERT_FALSE(vm.main_ended());
  TEST_ASSERT_EQUAL_STRING("0d1cef01", eval_text(vm, "checkAlive()").c_str());
  TEST_ASSERT_EQUAL_STRING("5", eval_text(vm, "x").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval_text(vm, "u").c_str());
}

// A checkAlive defined in om.lua is overridden by main.lua, which defines it after `require "om"`.
void test_check_alive_of_om_is_overridden_by_main()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  const char *om = "function checkAlive() return 'om' end\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om)));
  TEST_ASSERT_EQUAL_STRING("0d1cef01", eval_text(vm, "checkAlive()").c_str());
}

// Without a:\MAIN.LUA the start fails with the open error text (NEW-8: "cannot open <name>") and "brak main.lua".
void test_missing_main_lua_fails_with_open_error()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  test_support::use_mem_files(vm);
  TEST_ASSERT_FALSE(vm.load_main(grenton::runtime::clu_env::kMainFile, nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_STRING("cannot open a:\\main.lua", vm.load_error());
  TEST_ASSERT_EQUAL_STRING("brak main.lua", vm.load_diag());
  TEST_ASSERT_FALSE(vm.scripts_loaded());
}

// A main.lua that returns before its loop fails the start; one with a runtime error keeps the text with the chunk
// name "@a:\main.lua".
void test_main_lua_without_loop_fails()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  test_support::use_mem_files(vm);
  put_a("MAIN.LUA", "x = 1\n");
  TEST_ASSERT_FALSE(vm.load_main(grenton::runtime::clu_env::kMainFile, nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_STRING("", vm.load_error());
  TEST_ASSERT_EQUAL_STRING("błąd skryptu main.lua", vm.load_diag());
  put_a("MAIN.LUA", "\nerror('stop')\n");
  TEST_ASSERT_FALSE(vm.load_main(grenton::runtime::clu_env::kMainFile, nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_STRING("a:\\main.lua:2: stop", vm.load_error());
}

// The main job that ends in a later loop pass is reported once by main_ended() with its Lua text.
void test_main_job_end_in_a_later_pass_is_reported()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  test_support::use_mem_files(vm);
  put_a("MAIN.LUA", "n = 0\nrepeat\n  SYSTEM.Loop()\n  n = n + 1\nuntil n == 2\nerror('end')\n");
  TEST_ASSERT_TRUE(vm.load_main(grenton::runtime::clu_env::kMainFile, nullptr, 0, nullptr));
  vm.poll_jobs(0);
  TEST_ASSERT_FALSE(vm.main_ended());
  vm.poll_jobs(0);
  TEST_ASSERT_TRUE(vm.main_ended());
  TEST_ASSERT_FALSE(vm.scripts_loaded());
  TEST_ASSERT_EQUAL_STRING("a:\\main.lua:6: end", vm.load_error());
}

// A syntax error in om.lua is the checkload error of the CLU searcher with the file name a:\om.lua.
void test_om_syntax_error_names_the_file()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  const char *om = "x = = 1\n";
  TEST_ASSERT_FALSE(test_support::load_scripts(vm, "", 0, om, std::strlen(om)));
  TEST_ASSERT_EQUAL_STRING("error loading module 'om' from file 'a:\\om.lua':\n"
                           "\ta:\\om.lua:1: unexpected symbol near '='",
                           vm.load_error());
}

// The Lua file searcher returns the chunk and the file name (the loader's second value).
void test_file_searcher_returns_the_file_name()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, "", 0));
  TEST_ASSERT_EQUAL_STRING("2", eval_text(vm, "select('#', package.searchers[2]('user'))").c_str());
  TEST_ASSERT_EQUAL_STRING("a:\\user.lua", eval_text(vm, "select(2, package.searchers[2]('user'))").c_str());
}

// SYSTEM.Wait at the top level of main.lua blocks in the host (the CLU main thread cannot yield); SYSTEM.Loop yields.
void test_wait_in_main_lua_blocks()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  vm.set_host(&test_clock, &test_sleep, 30000);
  test_support::use_mem_files(vm);
  put_a("MAIN.LUA", "SYSTEM.Wait(50)\nwaited = true\nrepeat SYSTEM.Loop() until 1==2\n");
  TEST_ASSERT_TRUE(vm.load_main(grenton::runtime::clu_env::kMainFile, nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_UINT32(50u, s_slept);
  TEST_ASSERT_EQUAL_STRING("true", eval_text(vm, "waited").c_str());
}

// coroutine.isyieldable() is false and coroutine.running() gives the main thread and true in the main job (NEW-9);
// in an event handler they keep the Lua answers.
void test_main_job_looks_like_the_main_thread()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  test_support::use_mem_files(vm);
  put_a("MAIN.LUA", "CLU = OBJECT:new(0, 1, 'CLU')\n"
                    "y = coroutine.isyieldable()\n"
                    "local co, main = coroutine.running()\n"
                    "m = main\n"
                    "t = type(co)\n"
                    "CLU:add_event(0, function() hy = coroutine.isyieldable() local _, hm = coroutine.running() "
                    "hmain = hm end)\n"
                    "SYSTEM.Init()\n"
                    "repeat SYSTEM.Loop() until 1==2\n");
  TEST_ASSERT_TRUE(vm.load_main(grenton::runtime::clu_env::kMainFile, nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_STRING("false", eval_text(vm, "y").c_str());
  TEST_ASSERT_EQUAL_STRING("true", eval_text(vm, "m").c_str());
  TEST_ASSERT_EQUAL_STRING("thread", eval_text(vm, "t").c_str());
  test_support::run_on_init(vm);
  TEST_ASSERT_EQUAL_STRING("true", eval_text(vm, "hy").c_str());
  TEST_ASSERT_EQUAL_STRING("false", eval_text(vm, "hmain").c_str());
}

// SYSTEM.Init returns exactly one nil, also on the second call, which neither checks CONFIG.TXT again nor queues
// OnInit again.
void test_system_init_returns_one_nil_and_runs_once()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  s_config_calls = 0;
  s_bad_main_calls = 0;
  s_config_exists = true;
  vm.set_config_check(&fake_config_exists, &fake_bad_main, nullptr);
  const char *om = "CLU = OBJECT:new(0, 1, 'CLU')\ninits = 0\nCLU:add_event(0, function() inits = inits + 1 end)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om)));
  TEST_ASSERT_EQUAL_INT(1, s_config_calls);
  TEST_ASSERT_EQUAL_STRING("1", eval_text(vm, "select('#', SYSTEM.Init())").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval_text(vm, "SYSTEM.Init()").c_str());
  TEST_ASSERT_EQUAL_INT(1, s_config_calls);
  TEST_ASSERT_EQUAL_INT(0, s_bad_main_calls);
  test_support::run_on_init(vm);
  vm.advance(1000);
  TEST_ASSERT_EQUAL_STRING("1", eval_text(vm, "inits").c_str());
  vm.set_config_check(nullptr, nullptr, nullptr);
}

// Without CONFIG.TXT the first SYSTEM.Init calls the bad-main path once (lSystem_ReadConfigTxt).
void test_system_init_without_config_calls_bad_main()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  s_config_calls = 0;
  s_bad_main_calls = 0;
  s_config_exists = false;
  vm.set_config_check(&fake_config_exists, &fake_bad_main, nullptr);
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, "", 0));
  eval_text(vm, "SYSTEM.Init()");
  TEST_ASSERT_EQUAL_INT(1, s_config_calls);
  TEST_ASSERT_EQUAL_INT(1, s_bad_main_calls);
  s_config_exists = true;
  vm.set_config_check(nullptr, nullptr, nullptr);
}

// OnInit runs only from the first advance() at least 100 ms after the start, with the CLU object as sender and
// event_args {3456}.
void test_oninit_runs_100_ms_after_start_with_3456()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  vm.set_host(&test_clock, &test_sleep, 30000);
  s_clock = 1000;
  const char *om = "CLU = OBJECT:new(0, 1, 'CLU')\n"
                   "CLU:add_event(0, function(s, a) arg = a[1] n = #a same = tostring(s) == tostring(CLU) end)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), &test_clock, 0, nullptr));
  vm.advance(1099);
  TEST_ASSERT_EQUAL_STRING("nil", eval_text(vm, "arg").c_str());
  vm.advance(1100);
  TEST_ASSERT_EQUAL_STRING("3456", eval_text(vm, "arg").c_str());
  TEST_ASSERT_EQUAL_STRING("1", eval_text(vm, "n").c_str());
  TEST_ASSERT_EQUAL_STRING("true", eval_text(vm, "same").c_str());
}

// A Timer created in om.lua does not tick before OnInit; after the init confirmation it catches up from its creation.
void test_timer_waits_for_oninit_then_catches_up()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  vm.set_host(&test_clock, &test_sleep, 30000);
  s_clock = 1000;
  const char *om = "CLU = OBJECT:new(0, 1, 'CLU')\n"
                   "TIM = OBJECT:new(6, 'TIM1')\n"
                   "hits = 0\n"
                   "TIM:add_event(0, function() hits = hits + 1 end)\n"
                   "TIM:set(0, 300)\nTIM:set(1, 1)\nTIM:execute(0)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), &test_clock, 0, nullptr));
  TEST_ASSERT_EQUAL_UINT32(0u, vm.advance(1050));
  TEST_ASSERT_EQUAL_STRING("0", eval_text(vm, "hits").c_str());
  // OnInit at 2100 unblocks; the catch-up runs the 11 steps since the creation at 1000: 3 periods of 300 ms.
  const std::uint32_t steps = vm.advance(2100);
  TEST_ASSERT_EQUAL_UINT32(11u, steps);
  TEST_ASSERT_EQUAL_STRING("3", eval_text(vm, "hits").c_str());
}

// With every coroutine busy the start still succeeds and OnInit is dropped and counted (F-47).
void test_oninit_dropped_when_no_coroutine()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  const char *om = "CLU = OBJECT:new(0, 1, 'CLU')\n"
                   "CLU:add_event(0, function() inited = true end)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om)));
  // 255 parked req: coroutines plus the main job fill the pool of 256.
  char out[16] = {};
  for (int i = 0; i < 255; ++i)
  {
    vm.eval("SYSTEM.Wait(100000)", out, sizeof out, nullptr, 0);
  }
  const int dropped = vm.dropped_events();
  test_support::run_on_init(vm);
  TEST_ASSERT_EQUAL_INT(dropped + 1, vm.dropped_events());
  // A req: needs a coroutine too, so the global is read directly.
  TEST_ASSERT_EQUAL_INT(LUA_TNIL, lua_getglobal(vm.state(), "inited"));
  lua_pop(vm.state(), 1);
  TEST_ASSERT_TRUE(vm.scripts_loaded());
}

// loadfile reads the CLU volumes: a chunk "@a:\x.lua" (error positions with that name), env as its upvalue, a
// missing file or a panel path gives nil and "cannot open <name>"; no '#' line skip; binary chunks load.
void test_loadfile_reads_clu_volumes()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, "", 0));
  put_a("X.LUA", "return 7, ...\n");
  put_a("E.LUA", "\nerror('bad')\n");
  put_a("H.LUA", "#!/bin/lua\nreturn 1\n");
  put_a("G.LUA", "return z\n");
  TEST_ASSERT_EQUAL_STRING("function", eval_text(vm, "type(loadfile('a:\\\\x.lua'))").c_str());
  TEST_ASSERT_EQUAL_STRING("7", eval_text(vm, "loadfile('a:\\\\x.lua')()").c_str());
  TEST_ASSERT_EQUAL_STRING("a:\\e.lua:2: bad", eval_text(vm, "select(2, pcall(loadfile('a:\\\\e.lua')))").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval_text(vm, "(loadfile('a:\\\\none.lua'))").c_str());
  TEST_ASSERT_EQUAL_STRING("cannot open a:\\none.lua", eval_text(vm, "select(2, loadfile('a:\\\\none.lua'))").c_str());
  TEST_ASSERT_EQUAL_STRING("cannot open /fs/user-storage.txt",
                           eval_text(vm, "select(2, loadfile('/fs/user-storage.txt'))").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval_text(vm, "(loadfile('a:\\\\h.lua'))").c_str());
  TEST_ASSERT_EQUAL_STRING("8", eval_text(vm, "loadfile('a:\\\\g.lua', 't', {z = 8})()").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval_text(vm, "(loadfile('a:\\\\x.lua', 'b'))").c_str());
  TEST_ASSERT_EQUAL_STRING("5", eval_text(vm, "load(string.dump(function() return 5 end))()").c_str());
  // Without a name: an empty chunk (NEW-7).
  TEST_ASSERT_EQUAL_STRING("0", eval_text(vm, "select('#', loadfile()())").c_str());
}

// A binary chunk stored as a file loads through loadfile like the CLU luaL_loadfilex (lua_load with mode NULL).
void test_loadfile_takes_a_binary_chunk()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, "", 0));
  char out[256] = {};
  const grenton::runtime::ReqReply reply =
      vm.eval("string.dump(function() return 42 end)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  lua_State *L = vm.state();
  luaL_loadstring(L, "return string.dump(function() return 42 end)");
  lua_call(L, 0, 1);
  std::size_t n = 0;
  const char *bytes = lua_tolstring(L, -1, &n);
  test_support::mem_put(Volume::A, "BIN.LUA", bytes, n);
  lua_pop(L, 1);
  TEST_ASSERT_EQUAL_STRING("42", eval_text(vm, "loadfile('a:\\\\bin.lua')()").c_str());
  TEST_ASSERT_EQUAL_STRING("nil", eval_text(vm, "(loadfile('a:\\\\bin.lua', 't'))").c_str());
}

// dofile runs the chunk and returns all its values; a missing file raises the open error.
void test_dofile_returns_all_values()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, "", 0));
  put_a("D.LUA", "return 1, 2, 3\n");
  test_support::mem_put(Volume::M, "D.LUA", "return 'm'\n", 11);
  TEST_ASSERT_EQUAL_STRING("3", eval_text(vm, "select('#', dofile('a:\\\\d.lua'))").c_str());
  TEST_ASSERT_EQUAL_STRING("3", eval_text(vm, "select(3, dofile('a:\\\\d.lua'))").c_str());
  TEST_ASSERT_EQUAL_STRING("m", eval_text(vm, "dofile('m:\\\\d.lua')").c_str());
  TEST_ASSERT_EQUAL_STRING("cannot open a:\\none.lua", eval_text(vm,
                                                                 "select(2, pcall(dofile, 'a:\\\\none.lua'))").c_str());
}

// The emergency script runs with the chunk name "@a:\emergncy.lua": a runtime error names that file.
void test_emergency_chunk_name()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  const char *script = "SYSTEM.Init()\nfunction f() error('e') end\nrepeat SYSTEM.Loop() until 1==2\n";
  TEST_ASSERT_TRUE(vm.load_emergency(grenton::runtime::clu_env::kEmergencyFile, script, std::strlen(script),
                                     nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_STRING("a:\\emergncy.lua:2: e", eval_text(vm, "select(2, pcall(f))").c_str());
  // The file on a: wins over the built-in text.
  test_support::use_mem_files(vm);
  put_a("EMERGNCY.LUA", "x = 'file'\nrepeat SYSTEM.Loop() until 1==2\n");
  TEST_ASSERT_TRUE(vm.load_emergency(grenton::runtime::clu_env::kEmergencyFile, script, std::strlen(script),
                                     nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_STRING("file", eval_text(vm, "x").c_str());
  TEST_ASSERT_TRUE(vm.emergency());
}

// Test clock of the emergency budget test: 10 ms more on every read.
std::uint32_t s_step_clock_ms = 0;

// Returns the step clock and moves it on by 10 ms.
std::uint32_t step_clock()
{
  s_step_clock_ms += 10;
  return s_step_clock_ms;
}

// An emergency script that loops before its SYSTEM.Loop is aborted by the load budget (D-10): no start, panic.
void test_emergency_load_budget()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  const char *script = "while true do end\n";
  s_step_clock_ms = 0;
  TEST_ASSERT_FALSE(vm.load_emergency(nullptr, script, std::strlen(script), step_clock, 50, nullptr));
  TEST_ASSERT_TRUE(vm.panic());
  TEST_ASSERT_EQUAL_STRING("przekroczony czas wczytywania", vm.load_diag());
}

std::string s_order;

// Internal handler of the queue test: appends its tag.
void tag_handler(lua_State *, void *ctx, const grenton::runtime::EventArgs &)
{
  s_order += static_cast<const char *>(ctx);
}

// The event queue runs internal handlers and Lua handlers in FIFO order after the current call; an event raised by a
// handler is appended and runs in the same pass.
void test_event_queue_is_fifo_after_the_call()
{
  grenton::runtime::Vm vm;
  open_fresh(vm);
  const char *om = "CLU = OBJECT:new(0, 1, 'CLU')\n"
                   "TIM = OBJECT:new(6, 'TIM1')\n"
                   "order = ''\n"
                   "TIM:add_event(1, function() order = order .. 'S' TIM:execute(1) end)\n"
                   "TIM:add_event(2, function() order = order .. 'P' end)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om)));
  s_order.clear();
  grenton::runtime::queue_internal_event(vm.state(), &tag_handler, const_cast<char *>("a"));
  grenton::runtime::raise_event(vm.state(), 1, 1);
  grenton::runtime::queue_internal_event(vm.state(), &tag_handler, const_cast<char *>("b"));
  TEST_ASSERT_EQUAL_STRING("", eval_text(vm, "order").c_str());
  // eval ran the queue after its own (empty) call: a, OnStart, b, then OnStop raised by OnStart.
  TEST_ASSERT_EQUAL_STRING("ab", s_order.c_str());
  TEST_ASSERT_EQUAL_STRING("SP", eval_text(vm, "order").c_str());
}

// Runs the start and Lua environment tests.
int main()
{
  if (!test_support::register_all_classes())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_prod_main_lua_starts_and_defines_check_alive);
  RUN_TEST(test_check_alive_of_om_is_overridden_by_main);
  RUN_TEST(test_missing_main_lua_fails_with_open_error);
  RUN_TEST(test_main_lua_without_loop_fails);
  RUN_TEST(test_main_job_end_in_a_later_pass_is_reported);
  RUN_TEST(test_om_syntax_error_names_the_file);
  RUN_TEST(test_file_searcher_returns_the_file_name);
  RUN_TEST(test_wait_in_main_lua_blocks);
  RUN_TEST(test_main_job_looks_like_the_main_thread);
  RUN_TEST(test_system_init_returns_one_nil_and_runs_once);
  RUN_TEST(test_system_init_without_config_calls_bad_main);
  RUN_TEST(test_oninit_runs_100_ms_after_start_with_3456);
  RUN_TEST(test_timer_waits_for_oninit_then_catches_up);
  RUN_TEST(test_oninit_dropped_when_no_coroutine);
  RUN_TEST(test_loadfile_reads_clu_volumes);
  RUN_TEST(test_loadfile_takes_a_binary_chunk);
  RUN_TEST(test_dofile_returns_all_values);
  RUN_TEST(test_emergency_chunk_name);
  RUN_TEST(test_emergency_load_budget);
  RUN_TEST(test_event_queue_is_fifo_after_the_call);
  return UNITY_END();
}
