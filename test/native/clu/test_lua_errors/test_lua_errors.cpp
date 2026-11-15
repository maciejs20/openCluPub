// Purpose: native tests of the runtime Lua error record of the Vm (lib/clu/grenton_runtime, Vm::lua_errors and
// Vm::take_lua_error, Z-880): an event handler failing at its start or after a resume is counted and its Lua text
// queued with the sender and the site; repeats merge, the queue is bounded, slice timeouts, req: errors and the main
// job are not counted here, close() resets.
// Run: bash .claude/skills/openclu-coding/test.sh test_lua_errors

#include "class_catalog.h"
#include "clu_registry.h"
#include "req_eval.h"
#include "../../support/main_lua.h"
#include "../../support/registry.h"

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

using grenton::runtime::LuaError;
using grenton::runtime::LuaErrorSite;
using grenton::runtime::Vm;

namespace
{

std::uint32_t g_now = 0;

// Clock that stays at g_now.
std::uint32_t still_clock()
{
  return g_now;
}

// Clock that advances 1000 ms on every read (drives the slice limit).
std::uint32_t advancing_clock()
{
  g_now += 1000;
  return g_now;
}

// Loads a project whose local CLU (slot 0) runs `handler` on event 5, with `clock` and a 500 ms slice.
void load_handler(Vm &vm, const char *handler, std::uint32_t (*clock)())
{
  char om[512];
  std::snprintf(om, sizeof om,
                "CLU = OBJECT:new(0, 1, \"CLU\")\n"
                "done = 0\n"
                "function Handler() %s end\n"
                "CLU:add_event(5, Handler)\n",
                handler);
  g_now = 0;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  vm.set_host(clock, nullptr, 0);
  vm.set_slice_limit(500);
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
}

// Raises event 5 of the local CLU `times` times and runs the event queue.
void raise(Vm &vm, int times)
{
  for (int i = 0; i < times; ++i)
  {
    grenton::runtime::raise_event(vm.state(), 0, 5);
  }
  vm.run_events();
}

} // namespace

// Nothing shared to reset (every test makes its own Vm).
void setUp() {}
// Nothing to release.
void tearDown() {}

// A handler failing at its start: counted, its exact Lua text queued with sender slot 0 and site Start.
void test_handler_error_at_start_is_queued()
{
  Vm vm;
  load_handler(vm, "error(\"boom\", 0)", still_clock);
  raise(vm, 1);
  TEST_ASSERT_EQUAL_UINT32(1, vm.lua_errors());
  LuaError e;
  TEST_ASSERT_TRUE(vm.take_lua_error(e));
  TEST_ASSERT_EQUAL_INT16(0, e.sender);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LuaErrorSite::Start), static_cast<int>(e.site));
  TEST_ASSERT_EQUAL_UINT16(1, e.count);
  TEST_ASSERT_EQUAL_STRING("boom", e.text);
  TEST_ASSERT_FALSE(vm.take_lua_error(e));
}

// The Lua text keeps the script position (file:line: message) as Lua raised it.
void test_error_text_keeps_position()
{
  Vm vm;
  load_handler(vm, "local x = nil; x.y = 1", still_clock);
  raise(vm, 1);
  LuaError e;
  TEST_ASSERT_TRUE(vm.take_lua_error(e));
  TEST_ASSERT_EQUAL_STRING("a:\\om.lua:3: attempt to index a nil value (local 'x')", e.text);
}

// A non-string error object is described by its type.
void test_non_string_error_object()
{
  Vm vm;
  load_handler(vm, "error({})", still_clock);
  raise(vm, 1);
  LuaError e;
  TEST_ASSERT_TRUE(vm.take_lua_error(e));
  TEST_ASSERT_EQUAL_STRING("(error object is a table value)", e.text);
}

// The same error of the same sender twice before a take is one entry with count 2.
void test_repeat_merges_into_one_entry()
{
  Vm vm;
  load_handler(vm, "error(\"boom\", 0)", still_clock);
  raise(vm, 2);
  TEST_ASSERT_EQUAL_UINT32(2, vm.lua_errors());
  LuaError e;
  TEST_ASSERT_TRUE(vm.take_lua_error(e));
  TEST_ASSERT_EQUAL_UINT16(2, e.count);
  TEST_ASSERT_FALSE(vm.take_lua_error(e));
}

// Different texts are separate entries in their order; beyond kLuaErrorQueue they are only counted as unqueued (once
// taken, the count is cleared).
void test_queue_is_bounded()
{
  Vm vm;
  load_handler(vm, "done = done + 1 error(\"e\" .. done, 0)", still_clock);
  raise(vm, static_cast<int>(grenton::runtime::kLuaErrorQueue) + 1);
  TEST_ASSERT_EQUAL_UINT32(grenton::runtime::kLuaErrorQueue + 1, vm.lua_errors());
  LuaError e;
  for (std::size_t i = 1; i <= grenton::runtime::kLuaErrorQueue; ++i)
  {
    char expect[8];
    std::snprintf(expect, sizeof expect, "e%u", static_cast<unsigned>(i));
    TEST_ASSERT_TRUE(vm.take_lua_error(e));
    TEST_ASSERT_EQUAL_STRING(expect, e.text);
  }
  TEST_ASSERT_FALSE(vm.take_lua_error(e));
  TEST_ASSERT_EQUAL_UINT32(1, vm.take_lua_errors_unqueued());
  TEST_ASSERT_EQUAL_UINT32(0, vm.take_lua_errors_unqueued());
}

// A handler failing after SYSTEM.Wait is queued with site Resume.
void test_error_after_resume()
{
  Vm vm;
  load_handler(vm, "SYSTEM.Wait(10) error(\"late\", 0)", still_clock);
  raise(vm, 1);
  TEST_ASSERT_EQUAL_UINT32(0, vm.lua_errors());
  g_now = 11;
  vm.poll_jobs(g_now);
  TEST_ASSERT_EQUAL_UINT32(1, vm.lua_errors());
  LuaError e;
  TEST_ASSERT_TRUE(vm.take_lua_error(e));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LuaErrorSite::Resume), static_cast<int>(e.site));
  TEST_ASSERT_EQUAL_INT16(0, e.sender);
  TEST_ASSERT_EQUAL_STRING("late", e.text);
}

// A slice timeout is reported by slice_timeouts() only, not as a runtime error.
void test_slice_timeout_not_counted()
{
  Vm vm;
  load_handler(vm, "while true do end", advancing_clock);
  raise(vm, 1);
  TEST_ASSERT_EQUAL_UINT32(1, vm.slice_timeouts());
  TEST_ASSERT_EQUAL_UINT32(0, vm.lua_errors());
  LuaError e;
  TEST_ASSERT_FALSE(vm.take_lua_error(e));
}

// A req: runtime error is answered through its reply (and logged by the req: path), not counted here.
void test_req_error_not_counted()
{
  Vm vm;
  load_handler(vm, "", still_clock);
  char out[32] = {};
  const grenton::runtime::ReqReply reply = vm.eval("error(\"x\", 0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_UINT32(0, vm.lua_errors());
}

// close() forgets the count and the queue (they belong to the closed project).
void test_close_resets()
{
  Vm vm;
  load_handler(vm, "done = done + 1 error(\"e\" .. done, 0)", still_clock);
  raise(vm, static_cast<int>(grenton::runtime::kLuaErrorQueue) + 1);
  vm.close();
  TEST_ASSERT_EQUAL_UINT32(0, vm.lua_errors());
  TEST_ASSERT_EQUAL_UINT32(0, vm.take_lua_errors_unqueued());
  LuaError e;
  TEST_ASSERT_FALSE(vm.take_lua_error(e));
}

// A handler that ends normally records nothing.
void test_good_handler_records_nothing()
{
  Vm vm;
  load_handler(vm, "done = done + 1", still_clock);
  raise(vm, 3);
  TEST_ASSERT_EQUAL_UINT32(0, vm.lua_errors());
  LuaError e;
  TEST_ASSERT_FALSE(vm.take_lua_error(e));
}

// Registers the CLU classes, then runs every test of the suite.
int main()
{
  if (!test_support::register_all_classes())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_handler_error_at_start_is_queued);
  RUN_TEST(test_error_text_keeps_position);
  RUN_TEST(test_non_string_error_object);
  RUN_TEST(test_repeat_merges_into_one_entry);
  RUN_TEST(test_queue_is_bounded);
  RUN_TEST(test_error_after_resume);
  RUN_TEST(test_slice_timeout_not_counted);
  RUN_TEST(test_req_error_not_counted);
  RUN_TEST(test_close_resets);
  RUN_TEST(test_good_handler_records_nothing);
  return UNITY_END();
}
