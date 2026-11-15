// C-stack guard of the Lua VM (Z-545): the decision at the reserve boundary, the error path of a raise, calls
// outside the guarded range, and a real Lua VM whose deep recursion and nested string.gsub end in the Lua error
// "C stack overflow" from the guard (small injected budget) instead of a crash.
// Run: bash .claude/skills/openclu-coding/test.sh test_lua_stack_guard

#include "lua_stack_guard.h"
#include "lua_unwind.h"

#include <unity.h>

#include <cstdint>
#include <cstring>

#include "lua.hpp"

namespace
{
using lua_stack_guard::Action;
using lua_stack_guard::State;

constexpr std::uintptr_t kLow = 0x10000;
constexpr std::uintptr_t kHigh = 0x20000;
constexpr std::size_t kReserve = 8192;

// State with the guarded range [kLow, kHigh) and kReserve.
State make_state()
{
  State s;
  s.low = kLow;
  s.high = kHigh;
  s.reserve = kReserve;
  return s;
}

// Current frame address of the test (top of the budget the VM tests get).
std::uintptr_t here()
{
  return reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0));
}

// Runs `code` in a fresh VM under a guarded range that leaves `budget` bytes below the current frame, with
// kReserve; returns the pcall status and copies the error text to `err`.
// Unwind probes of the pure tests: no handler / a handler.
bool probe_no_handler(lua_State *)
{
  return false;
}
// Guard handler of the probe runs: always lets the call through.
bool probe_handler(lua_State *)
{
  return true;
}

// Runs code in a fresh Lua state with the guard bounds set to budget bytes below this frame; the luaL_dostring
// result, the error text in err.
int run_guarded(const char *code, std::size_t budget, char *err, std::size_t err_len)
{
  const std::uintptr_t top = here();
  lua_stack_guard::set_bounds(top - budget, top + 4096, kReserve);
  lua_State *L = luaL_newstate();
  luaL_openlibs(L);
  const int rc = luaL_dostring(L, code);
  err[0] = '\0';
  if (rc != LUA_OK && lua_isstring(L, -1))
  {
    std::strncpy(err, lua_tostring(L, -1), err_len - 1);
    err[err_len - 1] = '\0';
  }
  lua_close(L);
  lua_stack_guard::set_bounds(0, 0, 0);
  return rc;
}
} // namespace

// Resets the guard before every test.
void setUp()
{
  lua_stack_guard::set_bounds(0, 0, 0);
}

// Nothing to clean up.
void tearDown()
{
}

// Exactly reserve bytes left: no raise; one byte less: raise.
void test_reserve_boundary()
{
  State s = make_state();
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None),
                    static_cast<int>(lua_stack_guard::decide(s, kLow + kReserve, nullptr, nullptr)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Raise),
                    static_cast<int>(lua_stack_guard::decide(s, kLow + kReserve - 1, nullptr, nullptr)));
}

// A stack pointer outside the guarded range (another task) or a guard without bounds never raises.
void test_outside_range_and_off()
{
  State s = make_state();
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None),
                    static_cast<int>(lua_stack_guard::decide(s, kLow - 1, nullptr, nullptr)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None),
                    static_cast<int>(lua_stack_guard::decide(s, kHigh, nullptr, nullptr)));
  State off;
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None),
                    static_cast<int>(lua_stack_guard::decide(off, 100, nullptr, nullptr)));
  TEST_ASSERT_FALSE(s.tripped);
}

// The error path of a raise (deeper frames) is not checked; a call at the raise depth or after the unwind
// back above the reserve raises again.
void test_error_path_once_then_rearm()
{
  State s = make_state();
  const std::uintptr_t trip = kLow + 1000;
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Raise),
                    static_cast<int>(lua_stack_guard::decide(s, trip, nullptr, nullptr)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None),
                    static_cast<int>(lua_stack_guard::decide(s, trip - 200, nullptr, nullptr)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Raise),
                    static_cast<int>(lua_stack_guard::decide(s, trip, nullptr, nullptr)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None),
                    static_cast<int>(lua_stack_guard::decide(s, kLow + kReserve, nullptr, nullptr)));
  TEST_ASSERT_FALSE(s.tripped);
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Raise),
                    static_cast<int>(lua_stack_guard::decide(s, trip - 200, nullptr, nullptr)));
}

// Deep Lua recursion through C calls (pcall) ends in the guard's Lua error, not in Lua's own 200-level limit.
void test_deep_recursion_raises()
{
  char err[128];
  const std::uint32_t before = lua_stack_guard::raises();
  const int rc = run_guarded("local function f(n) local ok, e = pcall(f, n + 1) "
                             "if not ok then error(e, 0) end return n end f(1)",
                             kReserve + 16 * 1024, err, sizeof err);
  TEST_ASSERT_NOT_EQUAL(LUA_OK, rc);
  TEST_ASSERT_EQUAL_STRING("[string \"local function f(n) local ok, e = pcall(f, n ...\"]:1: C stack overflow", err);
  TEST_ASSERT_TRUE(lua_stack_guard::raises() > before);
}

// Below the reserve the probe decides: no handler on the thread gives Skip without tripping, a handler gives Raise.
void test_probe_skips_thread_without_handler()
{
  State s = make_state();
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Skip),
                    static_cast<int>(lua_stack_guard::decide(s, kLow + 100, &probe_no_handler, nullptr)));
  TEST_ASSERT_FALSE(s.tripped);
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Raise),
                    static_cast<int>(lua_stack_guard::decide(s, kLow + 100, &probe_handler, nullptr)));
  TEST_ASSERT_TRUE(s.tripped);
}

// Recursion through coroutine.wrap: the guard does not raise on a coroutine before its resume (no handler, the
// fallback would be the main thread) but inside the resumed one, so a resume without pcall ends in LUA_ERRRUN
// with "C stack overflow" instead of a panic.
void test_coroutine_recursion_raises_inside_resume()
{
  lua_stack_guard::set_unwind_probe(&grenton::runtime::lua_can_unwind);
  lua_State *L = luaL_newstate();
  luaL_openlibs(L);
  const std::uint32_t before = lua_stack_guard::raises();
  const std::uintptr_t top = here();
  lua_stack_guard::set_bounds(top - (kReserve + 16 * 1024), top + 4096, kReserve);
  lua_State *co = lua_newthread(L);
  TEST_ASSERT_EQUAL(LUA_OK, luaL_loadstring(L, "local function f(n) return coroutine.wrap(function() return f(n + 1) "
                                               "end)() end return f(1)"));
  lua_xmove(L, co, 1);
  const int rc = lua_resume(co, nullptr, 0);
  const char *msg = lua_tostring(co, -1);
  const bool overflow = msg != nullptr && std::strstr(msg, "C stack overflow") != nullptr;
  lua_stack_guard::set_bounds(0, 0, 0);
  lua_stack_guard::set_unwind_probe(nullptr);
  lua_close(L);
  TEST_ASSERT_EQUAL(LUA_ERRRUN, rc);
  TEST_ASSERT_TRUE(overflow);
  TEST_ASSERT_TRUE(lua_stack_guard::raises() > before);
}

// Nested string.gsub callbacks (a 4 KB luaL_Buffer per level) end in the guard's Lua error.
void test_nested_gsub_raises()
{
  char err[128];
  const std::uint32_t before = lua_stack_guard::raises();
  const int rc = run_guarded("local function g(s) return (s:gsub('.', function(c) return g(c .. c) end)) end g('x')",
                             kReserve + 16 * 1024, err, sizeof err);
  TEST_ASSERT_NOT_EQUAL(LUA_OK, rc);
  TEST_ASSERT_NOT_NULL(std::strstr(err, "C stack overflow"));
  TEST_ASSERT_TRUE(lua_stack_guard::raises() > before);
}

// A shallow script under the same budget runs normally and raises nothing.
void test_shallow_script_runs()
{
  char err[128];
  const std::uint32_t before = lua_stack_guard::raises();
  const int rc = run_guarded("local s = ('abc'):gsub('b', 'x') assert(s == 'axc')", kReserve + 64 * 1024, err,
                             sizeof err);
  TEST_ASSERT_EQUAL(LUA_OK, rc);
  TEST_ASSERT_EQUAL_UINT32(before, lua_stack_guard::raises());
}

// Unity entry point.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_reserve_boundary);
  RUN_TEST(test_outside_range_and_off);
  RUN_TEST(test_error_path_once_then_rearm);
  RUN_TEST(test_deep_recursion_raises);
  RUN_TEST(test_nested_gsub_raises);
  RUN_TEST(test_shallow_script_runs);
  RUN_TEST(test_probe_skips_thread_without_handler);
  RUN_TEST(test_coroutine_recursion_raises_inside_resume);
  return UNITY_END();
}
