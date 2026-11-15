// req: evaluation on the P-10 cases known from the measurement. error() gets no frame text; several
// results answer the last one (F-31).  Also checks the Lua library set matches the CLU (Z-92, D-02) and
// the slice limit of event coroutines and coroutines resumed after SYSTEM.Wait (D-10).
// Run: bash .claude/skills/openclu-coding/test.sh test_req_eval

#include "clu_env.h"
#include "req_eval.h"
#include "../../support/main_lua.h"

#include "class_catalog.h"
#include "clu_registry.h"
#include "../../support/registry.h"

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace
{

grenton::runtime::Vm vm;

// Evaluates body and asserts a Value answer equal to expect with an empty diagnostic.
void expect_value(const char *body, const char *expect)
{
  char out[160] = {};
  const grenton::runtime::ReqReply reply = vm.eval(body, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING(expect, out);
  TEST_ASSERT_EQUAL_STRING("", reply.diag);
}

std::uint32_t g_now = 0;

// Clock that advances 1000 ms on every read (time-limit test).
std::uint32_t advancing_clock()
{
  g_now += 1000;
  return g_now;
}

// Clock that advances 100 ms on every read (slice tests: the time of the abort shows which limit hit).
std::uint32_t slow_clock()
{
  g_now += 100;
  return g_now;
}

// Clock that never moves (a normal handler must finish without any limit firing).
std::uint32_t still_clock()
{
  return g_now;
}

// om.lua with the local CLU (slot 0): OnInit (event 0) runs `init`, event 5 runs `handler`.
void make_om(char *out, std::size_t cap, const char *init, const char *handler)
{
  std::snprintf(out, cap,
                "CLU = OBJECT:new(0, 1, \"CLU\")\n"
                "done = 0\n"
                "function OnInit() %s end\n"
                "function Handler() %s end\n"
                "CLU:add_event(0, OnInit)\n"
                "CLU:add_event(5, Handler)\n",
                init, handler);
}

// Loads `om` into `fresh` without a load budget, with the clock `clock` and a 500 ms slice.
void load_with_slice(grenton::runtime::Vm &fresh, const char *om, std::uint32_t (*clock)())
{
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_host(clock, nullptr, 0);
  fresh.set_slice_limit(500);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
}

// Reads global `done` of `fresh` as text.
void expect_done(grenton::runtime::Vm &fresh, const char *expect)
{
  char out[32] = {};
  const grenton::runtime::ReqReply reply = fresh.eval("done", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING(expect, out);
}

} // namespace

void setUp() {}
void tearDown() {}

// Single values format as on the CLU (P-10, F-32).
void test_known_single_values()
{
  expect_value("1", "1");
  expect_value("0x7fffffff+1", "2147483648");
  expect_value("7//2", "3");
  expect_value("math.maxinteger", "9223372036854775807");
  expect_value("1.5", "1.50");
  expect_value("-0.004", "-0.00");
  expect_value("true", "true");
  expect_value("nil", "nil");
  expect_value("\"a:b\"", "a:b");
}

// No result answers nil (F-31).
void test_no_results_become_nil()
{
  expect_value("", "nil");
}

// checkAlive is not a function of the runtime: main.lua defines it (the CLU has no C checkAlive).
void test_check_alive_comes_only_from_main_lua()
{
  expect_value("type(checkAlive)", "nil");
}

// A table answers "table: <pointer>" (F-32).
void test_table_keeps_type_prefix()
{
  char out[160] = {};
  const grenton::runtime::ReqReply reply = vm.eval("{}", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_TRUE(std::strncmp(out, "table: ", 7) == 0);
}

// A compile error gives no answer text (F-31).
void test_syntax_error_has_no_reply_text()
{
  char out[32];
  std::strcpy(out, "zostaje");
  const grenton::runtime::ReqReply reply = vm.eval(")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::CompileError), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_TRUE(reply.diag[0] != '\0');
}

// A runtime error gives no answer text (completion only on LUA_OK).
void test_runtime_error_is_not_a_wire_string()
{
  char out[32];
  std::strcpy(out, "zostaje");
  const grenton::runtime::ReqReply reply = vm.eval("error(\"x\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_TRUE(reply.diag[0] != '\0');
}

// A coroutine.wrap recursion: every level prefixes its position, the detail keeps the start and the cause at the end.
void test_coroutine_recursion_detail_keeps_cause()
{
  char out[32];
  const grenton::runtime::ReqReply reply =
      vm.eval("(function() local function f(n) return coroutine.wrap(function() return f(n + 1) end)() end "
              "return f(1) end)()",
              out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError), static_cast<int>(reply.kind));
  const std::size_t n = std::strlen(reply.detail);
  TEST_ASSERT_EQUAL_UINT32(sizeof reply.detail - 1, n);
  TEST_ASSERT_EQUAL_INT(0, std::strncmp(reply.detail, "(req):1: (req):1: ", 18));
  TEST_ASSERT_NOT_NULL(std::strstr(reply.detail, " \xE2\x80\xA6 "));
  TEST_ASSERT_EQUAL_STRING("(req):1: C stack overflow", reply.detail + n - 25);
}

// Several results answer the last one, formatted as one value (F-31).
void test_several_results_answer_the_last_one()
{
  char out[32];
  grenton::runtime::ReqReply reply = vm.eval("1, 2", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("2", out);
  reply = vm.eval("\"a\", nil", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("nil", out);
  reply = vm.eval("true, 2.5", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("2.50", out);
}

// Text answers follow the CLU answer buffer (F-32): up to 2047 B whole, 2048 B or more as an empty
// value; a smaller buffer (screen reads) reports any text that does not fit as TooLong.
void test_long_text_follows_clu_answer_buffer()
{
  static char out[grenton::runtime::kReqResultCap];
  grenton::runtime::ReqReply reply = vm.eval("string.rep(\"a\", 2047)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_UINT32(2047u, static_cast<std::uint32_t>(std::strlen(out)));
  std::strcpy(out, "zostaje");
  reply = vm.eval("string.rep(\"a\", 2048)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("", out);
  char small[1024];
  reply = vm.eval("string.rep(\"a\", 1024)", small, sizeof small, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::TooLong), static_cast<int>(reply.kind));
  reply = vm.eval("string.rep(\"a\", 3000)", small, sizeof small, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::TooLong), static_cast<int>(reply.kind));
}

// A req: body of 2047 B (the CLU receive buffer) runs; one byte more is refused.
void test_body_limit_is_clu_receive_buffer()
{
  static char body[2049];
  std::memset(body, ' ', sizeof body);
  body[0] = '1';
  char out[32];
  grenton::runtime::ReqReply reply = vm.eval(std::string_view(body, 2047), out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("1", out);
  reply = vm.eval(std::string_view(body, 2048), out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::TooLong), static_cast<int>(reply.kind));
}

// Z-92: io and debug libraries must be absent (CLU loadedlibs, dump:39426; D-02).
void test_io_library_is_nil()
{
  expect_value("type(io)", "nil");
}

// Z-92: debug library must be absent (CLU loadedlibs, dump:39426; D-02).
void test_debug_library_is_nil()
{
  expect_value("type(debug)", "nil");
}

// The os library is not in the CLU loadedlibs (5.15.24 IMG 0x2637c, dump:39426-39446): `os` is nil and not loaded.
void test_os_library_is_nil()
{
  expect_value("type(os)", "nil");
  expect_value("package.loaded.os == nil", "true");
}

// Z-92: CLU libraries base, coroutine, table, string, math, utf8, package are present (dump:39426).
void test_clu_libraries_are_present()
{
  expect_value("type(string)", "table");
  expect_value("type(table)", "table");
  expect_value("type(math)", "table");
  expect_value("type(coroutine)", "table");
  expect_value("type(utf8)", "table");
  expect_value("type(require)", "function");
}

// The evaluation budget stops an endless loop (D-10).
void test_time_limit_stops_a_loop()
{
  g_now = 0;
  char out[32];
  std::strcpy(out, "zostaje");
  // req: dokleja `return`, więc pętla musi być wyrażeniem.
  const grenton::runtime::ReqReply reply =
      vm.eval("(function() while true do end end)()", out, sizeof out, advancing_clock, 500);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL_STRING("przekroczony czas skryptu", reply.diag);
}

// An event handler that never yields is aborted after the slice and counted; the task continues (D-10).
void test_event_handler_loop_is_aborted_after_slice()
{
  char om[256];
  make_om(om, sizeof om, "", "while true do end");
  grenton::runtime::Vm fresh;
  g_now = 0;
  load_with_slice(fresh, om, slow_clock);
  const std::uint32_t start = g_now;
  grenton::runtime::raise_event(fresh.state(), 0, 5);
  fresh.run_events();
  TEST_ASSERT_EQUAL_UINT32(1, fresh.slice_timeouts());
  TEST_ASSERT_NOT_NULL(std::strstr(fresh.last_slice_timeout(), "time limit"));
  // Armed at start + 100, aborted at the first hook at or after start + 600.
  TEST_ASSERT_TRUE(g_now - start >= 600);
  TEST_ASSERT_TRUE(g_now - start < 5000);
  // The coroutine was freed: nothing is left to resume, and the VM still answers.
  fresh.poll_jobs(g_now + 10000);
  TEST_ASSERT_EQUAL_UINT32(1, fresh.slice_timeouts());
  expect_done(fresh, "0");
  // The counter and the text belong to the project: closing the VM resets them.
  fresh.close();
  TEST_ASSERT_EQUAL_UINT32(0, fresh.slice_timeouts());
  TEST_ASSERT_EQUAL_STRING("", fresh.last_slice_timeout());
}

// A coroutine resumed after SYSTEM.Wait that never yields again is aborted after the slice (D-10).
void test_loop_after_wait_is_aborted_after_slice()
{
  char om[256];
  make_om(om, sizeof om, "", "SYSTEM.Wait(10) done = 1 while true do end");
  grenton::runtime::Vm fresh;
  g_now = 0;
  load_with_slice(fresh, om, slow_clock);
  grenton::runtime::raise_event(fresh.state(), 0, 5);
  fresh.run_events();
  TEST_ASSERT_EQUAL_UINT32(0, fresh.slice_timeouts());
  const std::uint32_t start = g_now;
  fresh.poll_jobs(g_now + 1000);
  TEST_ASSERT_EQUAL_UINT32(1, fresh.slice_timeouts());
  TEST_ASSERT_TRUE(g_now - start >= 600);
  TEST_ASSERT_TRUE(g_now - start < 5000);
  fresh.poll_jobs(g_now + 10000);
  TEST_ASSERT_EQUAL_UINT32(1, fresh.slice_timeouts());
  expect_done(fresh, "1");
}

// A normal handler, also one that waits and resumes, runs to its end without a timeout.
void test_normal_handler_still_runs()
{
  char om[256];
  make_om(om, sizeof om, "", "done = done + 1 SYSTEM.Wait(10) done = done + 1");
  grenton::runtime::Vm fresh;
  g_now = 0;
  load_with_slice(fresh, om, still_clock);
  grenton::runtime::raise_event(fresh.state(), 0, 5);
  fresh.run_events();
  expect_done(fresh, "1");
  g_now += 20;
  fresh.poll_jobs(g_now);
  expect_done(fresh, "2");
  TEST_ASSERT_EQUAL_UINT32(0, fresh.slice_timeouts());
  TEST_ASSERT_EQUAL_STRING("", fresh.last_slice_timeout());
}

// A req: with a syntax error leaves no 10 s budget armed: a handler run 11 s later gets its own slice and ends.
void test_req_compile_error_leaves_no_budget()
{
  char om[256];
  make_om(om, sizeof om, "", "for i = 1, 5000 do end done = done + 1");
  grenton::runtime::Vm fresh;
  g_now = 0;
  load_with_slice(fresh, om, still_clock);
  char out[32] = {};
  const grenton::runtime::ReqReply reply = fresh.eval(")", out, sizeof out, still_clock, 10000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::CompileError), static_cast<int>(reply.kind));
  g_now += 11000;
  grenton::runtime::raise_event(fresh.state(), 0, 5);
  fresh.run_events();
  TEST_ASSERT_EQUAL_UINT32(0, fresh.slice_timeouts());
  expect_done(fresh, "1");
}

// Sender slots seen by the handler-fail hook (count and last slot).
int g_fail_count = 0;
int g_fail_slot = -1;
grenton::runtime::HandlerFail g_fail_kind = grenton::runtime::HandlerFail::Error;

// Handler-fail hook of the tests: records the sender and the kind.
void record_fail(lua_State *, int sender_slot, grenton::runtime::HandlerFail kind)
{
  g_fail_count += 1;
  g_fail_slot = sender_slot;
  g_fail_kind = kind;
}

// Lua function rf(): stands in for a remote call that failed (RemoteClu reports it the same way).
int lua_remote_failed(lua_State *state)
{
  grenton::runtime::note_remote_failed(state);
  return 0;
}

// Loads `handler` as the event-5 handler of the local CLU with the fail hook installed and raises event 5.
void raise_with_fail_hook(grenton::runtime::Vm &fresh, const char *handler)
{
  char om[256];
  make_om(om, sizeof om, "", handler);
  g_now = 0;
  g_fail_count = 0;
  g_fail_slot = -1;
  load_with_slice(fresh, om, still_clock);
  fresh.set_handler_fail_hook(record_fail);
  lua_register(fresh.state(), "rf", lua_remote_failed);
  grenton::runtime::raise_event(fresh.state(), 0, 5);
  fresh.run_events();
}

// SYSTEM.Wait keeps the caller's arguments and reads index 2 as the start like the CLU (Z-847): a text there is one
// Lua error at the resume, a number is the start (Wait(10, 15) at now 0 ends at the first poll).
void test_wait_second_argument_is_the_start()
{
  grenton::runtime::Vm text_arg;
  raise_with_fail_hook(text_arg, "done = done + 1 SYSTEM.Wait(10, \"x\") done = done + 1");
  expect_done(text_arg, "1");
  g_now = 1;
  text_arg.poll_jobs(g_now);
  expect_done(text_arg, "1");
  TEST_ASSERT_EQUAL_INT(1, g_fail_count);
  grenton::runtime::Vm number_arg;
  raise_with_fail_hook(number_arg, "done = done + 1 SYSTEM.Wait(10, 15) done = done + 1");
  g_now = 1;
  number_arg.poll_jobs(g_now);
  expect_done(number_arg, "2");
  TEST_ASSERT_EQUAL_INT(0, g_fail_count);
}

// SYSTEM.Wait(10) started at 0 ends only when more than 10 ms passed (tickstamp_is_timeout, Z-847).
void test_wait_end_is_strict()
{
  grenton::runtime::Vm fresh;
  raise_with_fail_hook(fresh, "done = done + 1 SYSTEM.Wait(10) done = done + 1");
  g_now = 10;
  fresh.poll_jobs(g_now);
  expect_done(fresh, "1");
  g_now = 11;
  fresh.poll_jobs(g_now);
  expect_done(fresh, "2");
}

// SYSTEM.Wait(10, 0): the caller's start 0 is read at every pass; at 5 it waits again, at 11 it ends (Z-847).
void test_wait_caller_start_waits_again()
{
  grenton::runtime::Vm fresh;
  raise_with_fail_hook(fresh, "done = done + 1 SYSTEM.Wait(10, 0) done = done + 1");
  g_now = 5;
  fresh.poll_jobs(g_now);
  expect_done(fresh, "1");
  g_now = 11;
  fresh.poll_jobs(g_now);
  expect_done(fresh, "2");
  TEST_ASSERT_EQUAL_INT(0, g_fail_count);
}

// SYSTEM:Loop collects above 2200 KB (l_system_loop, Z-847).
void test_gc_threshold()
{
  TEST_ASSERT_FALSE(grenton::runtime::clu_env::gc_due(2200));
  TEST_ASSERT_TRUE(grenton::runtime::clu_env::gc_due(2201));
}

// A handler that raises a Lua error is reported once with its sender slot.
void test_handler_error_is_reported_with_sender()
{
  grenton::runtime::Vm fresh;
  raise_with_fail_hook(fresh, "error(\"x\")");
  TEST_ASSERT_EQUAL_INT(1, g_fail_count);
  TEST_ASSERT_EQUAL_INT(0, g_fail_slot);
  TEST_ASSERT_TRUE(g_fail_kind == grenton::runtime::HandlerFail::Error);
  fresh.poll_jobs(g_now + 1000);
  TEST_ASSERT_EQUAL_INT(1, g_fail_count);
}

// A handler that fails after SYSTEM.Wait is reported when its resume ends, not before.
void test_handler_error_after_wait_is_reported_on_resume()
{
  grenton::runtime::Vm fresh;
  raise_with_fail_hook(fresh, "SYSTEM.Wait(10) error(\"x\")");
  TEST_ASSERT_EQUAL_INT(0, g_fail_count);
  g_now += 20;
  fresh.poll_jobs(g_now);
  TEST_ASSERT_EQUAL_INT(1, g_fail_count);
  TEST_ASSERT_EQUAL_INT(0, g_fail_slot);
}

// A handler that runs without error (also across a wait) is never reported.
void test_handler_without_error_is_not_reported()
{
  grenton::runtime::Vm fresh;
  raise_with_fail_hook(fresh, "done = 1 SYSTEM.Wait(10) done = 2");
  g_now += 20;
  fresh.poll_jobs(g_now);
  expect_done(fresh, "2");
  TEST_ASSERT_EQUAL_INT(0, g_fail_count);
}

// A failed remote call of a handler is reported as Remote with its sender, also after a wait; the handler goes on.
void test_handler_remote_failure_is_reported()
{
  grenton::runtime::Vm fresh;
  raise_with_fail_hook(fresh, "rf() done = 1 SYSTEM.Wait(10) rf() done = 2");
  TEST_ASSERT_EQUAL_INT(1, g_fail_count);
  TEST_ASSERT_EQUAL_INT(0, g_fail_slot);
  TEST_ASSERT_TRUE(g_fail_kind == grenton::runtime::HandlerFail::Remote);
  g_now += 20;
  fresh.poll_jobs(g_now);
  TEST_ASSERT_EQUAL_INT(2, g_fail_count);
  expect_done(fresh, "2");
}

// A failed remote call outside an event handler (req:) is not reported.
void test_remote_failure_outside_handler_is_not_reported()
{
  grenton::runtime::Vm fresh;
  raise_with_fail_hook(fresh, "");
  char out[32] = {};
  fresh.eval("rf()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(0, g_fail_count);
}

// A failing req: body is not an event handler and is not reported.
void test_req_error_is_not_reported()
{
  grenton::runtime::Vm fresh;
  raise_with_fail_hook(fresh, "");
  char out[32] = {};
  fresh.eval("error(\"x\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(0, g_fail_count);
}

// om.lua with the local CLU and a Timer (class 6) whose OnStart (event 1) runs `handler`.
void make_timer_om(char *out, std::size_t cap, const char *handler)
{
  std::snprintf(out, cap,
                "CLU = OBJECT:new(0, 1, \"CLU\")\n"
                "TIM = OBJECT:new(6, \"TIM1\")\n"
                "done = 0\n"
                "TIM:add_event(1, function() %s end)\n",
                handler);
}

// An event raised inside a req: is queued and runs right after the req: (Lua command queue, A-45 withdrawn): the
// req: itself still sees the state before the handler.
void test_event_raised_in_req_runs_after_it()
{
  char om[256];
  make_timer_om(om, sizeof om, "done = done + 1");
  grenton::runtime::Vm fresh;
  g_now = 0;
  load_with_slice(fresh, om, still_clock);
  char out[32] = {};
  const grenton::runtime::ReqReply reply =
      fresh.eval("(function() TIM:execute(0) return done end)()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("0", out);
  expect_done(fresh, "1");
  TEST_ASSERT_EQUAL_UINT32(0, fresh.slice_timeouts());
}

// A handler queued by a req: with its own deadline runs after the req: under its own slice (D-10), not the req:
// budget: an endless handler is cut after the slice and counted, the req: answers normally.
void test_event_after_req_gets_own_slice()
{
  char om[256];
  make_timer_om(om, sizeof om, "done = 1 while true do end");
  grenton::runtime::Vm fresh;
  g_now = 0;
  load_with_slice(fresh, om, slow_clock);
  char out[32] = {};
  const std::uint32_t start = g_now;
  const grenton::runtime::ReqReply reply =
      fresh.eval("(function() TIM:execute(0) return done end)()", out, sizeof out, slow_clock, 3000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("0", out);
  TEST_ASSERT_EQUAL_UINT32(1, fresh.slice_timeouts());
  TEST_ASSERT_TRUE(g_now - start >= 600);
  TEST_ASSERT_TRUE(g_now - start < 3000);
  expect_done(fresh, "1");
}

// `log` is the global table like luaopen_llogging (dump:433701-433721) opened with luaL_requiref(..., 1): the five
// functions sit in _G and package.loaded.log is _G.
void test_log_library_is_global_table()
{
  expect_value("log == _G", "true");
  expect_value("package.loaded.log == _G", "true");
  expect_value("log.logInfo == logInfo", "true");
  expect_value("print == log.print", "true");
  expect_value("type(log.logError) == 'function' and type(log.logWarning) == 'function'", "true");
  expect_value("type(log.logDebug)", "function");
}

// SYSTEM, OBJECT, log and global are in package.loaded like the CLU loadedlibs (IMG 0x2637c): require answers them.
void test_clu_libraries_answer_require()
{
  expect_value("require('SYSTEM') == SYSTEM", "true");
  expect_value("require('OBJECT') == OBJECT", "true");
  expect_value("require('log') == _G", "true");
  expect_value("require('global') == _G", "true");
  expect_value("type(SYSTEM.Init) == 'function' and type(OBJECT.new) == 'function'", "true");
}

// ready() follows clu_ctx.is_ready (F-43): false after the load, true once OnInit (>= 100 ms after SYSTEM.Init)
// and the ONINIT_CFM internal event ran, false again after a reload.
void test_ready_after_on_init_confirmation()
{
  char om[256];
  make_om(om, sizeof om, "done = 1", "");
  grenton::runtime::Vm fresh;
  g_now = 0;
  load_with_slice(fresh, om, still_clock);
  TEST_ASSERT_FALSE(fresh.ready());
  for (std::uint32_t t = 100; t <= 500; t += 100)
  {
    g_now = t;
    fresh.advance(t);
  }
  TEST_ASSERT_TRUE(fresh.ready());
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  TEST_ASSERT_FALSE(fresh.ready());
}

// Runs the req: evaluation tests.
int main()
{
  if (!test_support::register_all_classes() || !vm.open(nullptr, nullptr))
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_known_single_values);
  RUN_TEST(test_no_results_become_nil);
  RUN_TEST(test_check_alive_comes_only_from_main_lua);
  RUN_TEST(test_table_keeps_type_prefix);
  RUN_TEST(test_syntax_error_has_no_reply_text);
  RUN_TEST(test_runtime_error_is_not_a_wire_string);
  RUN_TEST(test_coroutine_recursion_detail_keeps_cause);
  RUN_TEST(test_several_results_answer_the_last_one);
  RUN_TEST(test_long_text_follows_clu_answer_buffer);
  RUN_TEST(test_body_limit_is_clu_receive_buffer);
  RUN_TEST(test_time_limit_stops_a_loop);
  RUN_TEST(test_io_library_is_nil);
  RUN_TEST(test_debug_library_is_nil);
  RUN_TEST(test_os_library_is_nil);
  RUN_TEST(test_clu_libraries_are_present);
  RUN_TEST(test_event_handler_loop_is_aborted_after_slice);
  RUN_TEST(test_loop_after_wait_is_aborted_after_slice);
  RUN_TEST(test_normal_handler_still_runs);
  RUN_TEST(test_wait_second_argument_is_the_start);
  RUN_TEST(test_wait_end_is_strict);
  RUN_TEST(test_wait_caller_start_waits_again);
  RUN_TEST(test_gc_threshold);
  RUN_TEST(test_handler_error_is_reported_with_sender);
  RUN_TEST(test_handler_error_after_wait_is_reported_on_resume);
  RUN_TEST(test_handler_without_error_is_not_reported);
  RUN_TEST(test_req_error_is_not_reported);
  RUN_TEST(test_handler_remote_failure_is_reported);
  RUN_TEST(test_remote_failure_outside_handler_is_not_reported);
  RUN_TEST(test_event_raised_in_req_runs_after_it);
  RUN_TEST(test_event_after_req_gets_own_slice);
  RUN_TEST(test_log_library_is_global_table);
  RUN_TEST(test_clu_libraries_answer_require);
  RUN_TEST(test_req_compile_error_leaves_no_budget);
  RUN_TEST(test_ready_after_on_init_confirmation);
  return UNITY_END();
}
