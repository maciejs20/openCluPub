// Lua heap budget: the byte sum, refusals past the limit and on a backend failure (counted apart), the interpreter
// recovering after a memory error, an event refused without memory instead of abort() (Z-543) and the Lua panic
// reaching the host hook.
// Run: bash .claude/skills/openclu-coding/test.sh test_lua_budget

#include "lua_budget.h"
#include "req_eval.h"
#include "class_catalog.h"
#include "../../support/main_lua.h"
#include "../../support/registry.h"

#include <unity.h>

#include <csetjmp>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace
{

// Backend allocation: malloc.
void *host_allocate(std::size_t size)
{
  return std::malloc(size);
}

// Backend reallocation: realloc.
void *host_reallocate(void *ptr, std::size_t size)
{
  return std::realloc(ptr, size);
}

// Backend reallocation that always fails (shrink refused).
void *fail_reallocate(void *, std::size_t)
{
  return nullptr;
}

// Backend release: free.
void host_release(void *ptr)
{
  std::free(ptr);
}

// While true the backend below refuses every allocation and growth: the budget has no headroom left.
bool g_exhausted = false;

// Backend allocation that fails while g_exhausted.
void *tiny_allocate(std::size_t size)
{
  return g_exhausted ? nullptr : std::malloc(size);
}

// Backend reallocation that fails while g_exhausted (a refused shrink keeps the old block, LuaBudget).
void *tiny_reallocate(void *ptr, std::size_t size)
{
  return g_exhausted ? nullptr : std::realloc(ptr, size);
}

// Panic text the hook saw and the point it jumps back to (the test's own recovery, as lua_atpanic allows).
char g_panic_text[64] = {};
std::jmp_buf g_panic_jump;

// Panic hook of the test: keeps the text and jumps back into the test instead of letting Lua abort().
void test_panic_hook(const char *message)
{
  std::snprintf(g_panic_text, sizeof g_panic_text, "%s", message);
  std::longjmp(g_panic_jump, 1);
}

// Backend of the three host functions.
grenton::runtime::HeapBackend host_backend()
{
  grenton::runtime::HeapBackend backend;
  backend.allocate = host_allocate;
  backend.reallocate = host_reallocate;
  backend.release = host_release;
  return backend;
}

// Frees `ptr` of `size` bytes through the budget (nullptr ignored).
void release(grenton::runtime::LuaBudget &budget, void *ptr, std::size_t size)
{
  if (ptr != nullptr)
  {
    grenton::runtime::LuaBudget::alloc(&budget, ptr, size, 0);
  }
}

} // namespace

// Unity hook: nothing to set up.
void setUp() {}

// Blocks add up in used(); peak() keeps the highest sum.
void test_blocks_sum_into_used_and_peak_is_max()
{
  grenton::runtime::LuaBudget budget(host_backend(), 1024);
  void *first = grenton::runtime::LuaBudget::alloc(&budget, nullptr, 0, 100);
  void *second = grenton::runtime::LuaBudget::alloc(&budget, nullptr, 0, 50);
  TEST_ASSERT_NOT_NULL(first);
  TEST_ASSERT_NOT_NULL(second);
  TEST_ASSERT_EQUAL_UINT32(150u, static_cast<std::uint32_t>(budget.used()));
  TEST_ASSERT_EQUAL_UINT32(150u, static_cast<std::uint32_t>(budget.peak()));
  release(budget, first, 100);
  TEST_ASSERT_EQUAL_UINT32(50u, static_cast<std::uint32_t>(budget.used()));
  TEST_ASSERT_EQUAL_UINT32(150u, static_cast<std::uint32_t>(budget.peak()));
  release(budget, second, 50);
}

// Growth past the limit is refused, counted in denied() (not failed()) and used() stays.
void test_over_limit_is_denied_without_changing_used()
{
  grenton::runtime::LuaBudget budget(host_backend(), 150);
  void *block = grenton::runtime::LuaBudget::alloc(&budget, nullptr, 0, 100);
  TEST_ASSERT_NOT_NULL(block);
  void *denied = grenton::runtime::LuaBudget::alloc(&budget, nullptr, 0, 1000);
  TEST_ASSERT_NULL(denied);
  TEST_ASSERT_EQUAL_UINT32(1u, budget.denied());
  TEST_ASSERT_EQUAL_UINT32(0u, budget.failed());
  TEST_ASSERT_EQUAL_UINT32(100u, static_cast<std::uint32_t>(budget.used()));
  release(budget, block, 100);
}

// Size 0 frees the block and lowers used() by its old size.
void test_free_reduces_used_by_osize()
{
  grenton::runtime::LuaBudget budget(host_backend(), 1024);
  void *block = grenton::runtime::LuaBudget::alloc(&budget, nullptr, 0, 80);
  TEST_ASSERT_NOT_NULL(block);
  grenton::runtime::LuaBudget::alloc(&budget, block, 80, 0);
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<std::uint32_t>(budget.used()));
}

// With ptr == nullptr osize is a type code, not a size.
void test_null_ptr_osize_is_not_a_size()
{
  grenton::runtime::LuaBudget budget(host_backend(), 1024);
  void *block = grenton::runtime::LuaBudget::alloc(&budget, nullptr, 0, 40);
  TEST_ASSERT_NOT_NULL(block);
  void *next = grenton::runtime::LuaBudget::alloc(&budget, nullptr, 4, 10);
  TEST_ASSERT_NOT_NULL(next);
  TEST_ASSERT_EQUAL_UINT32(50u, static_cast<std::uint32_t>(budget.used()));
  release(budget, block, 40);
  release(budget, next, 10);
}

// A shrink the backend refuses keeps the old block and is no refusal.
void test_failed_shrink_keeps_old_pointer_and_lowers_used()
{
  grenton::runtime::HeapBackend backend = host_backend();
  backend.reallocate = fail_reallocate;
  grenton::runtime::LuaBudget budget(backend, 1024);
  void *block = grenton::runtime::LuaBudget::alloc(&budget, nullptr, 0, 100);
  TEST_ASSERT_NOT_NULL(block);
  void *kept = grenton::runtime::LuaBudget::alloc(&budget, block, 100, 40);
  TEST_ASSERT_EQUAL_PTR(block, kept);
  TEST_ASSERT_EQUAL_UINT32(40u, static_cast<std::uint32_t>(budget.used()));
  TEST_ASSERT_EQUAL_UINT32(0u, budget.denied());
  TEST_ASSERT_EQUAL_UINT32(0u, budget.failed());
  std::free(block);
}

// Backend allocation that always fails (PSRAM exhausted).
void *fail_allocate(std::size_t)
{
  return nullptr;
}

// A backend without memory under the limit counts in failed(), never in denied(): a new block and a growth
// both, and used() stays (the dashboard then says "no PSRAM", not "limit").
void test_backend_failure_counted_apart_from_limit()
{
  // A real held block for the growth case.
  void *block = std::malloc(100);
  TEST_ASSERT_NOT_NULL(block);
  grenton::runtime::HeapBackend empty = host_backend();
  empty.allocate = fail_allocate;
  empty.reallocate = fail_reallocate;
  grenton::runtime::LuaBudget dry(empty, 1024);
  TEST_ASSERT_NULL(grenton::runtime::LuaBudget::alloc(&dry, nullptr, 0, 64));
  TEST_ASSERT_NULL(grenton::runtime::LuaBudget::alloc(&dry, block, 100, 200)); // growth of a held block
  TEST_ASSERT_EQUAL_UINT32(2u, dry.failed());
  TEST_ASSERT_EQUAL_UINT32(0u, dry.denied());
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<std::uint32_t>(dry.used()));
  // Past the limit is still a limit refusal, even with a dry backend (checked first).
  TEST_ASSERT_NULL(grenton::runtime::LuaBudget::alloc(&dry, nullptr, 0, 2048));
  TEST_ASSERT_EQUAL_UINT32(1u, dry.denied());
  TEST_ASSERT_EQUAL_UINT32(2u, dry.failed());
  std::free(block);
}

// The interpreter answers again after hitting the limit.
void test_interpreter_survives_heap_limit()
{
  grenton::runtime::LuaBudget budget(host_backend(), 256u * 1024u);
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(&grenton::runtime::LuaBudget::alloc, &budget));
  char out[32] = {};
  // eval prepends `return`, so the loop goes into a function.
  const grenton::runtime::ReqReply grown =
      vm.eval("(function() t = {} for i = 1, 1e6 do t[i] = i end end)()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_TRUE(grown.kind != grenton::runtime::ReqKind::Value);
  TEST_ASSERT_TRUE(budget.denied() > 0);
  const grenton::runtime::ReqReply next = vm.eval("1+1", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(next.kind));
  TEST_ASSERT_EQUAL_STRING("2", out);
}

// Unity runner.
// An event whose coroutine or arguments find no Lua memory is refused and counted (no abort(), Z-543); once memory
// is back the next event runs its handler with its argument.
void test_event_refused_without_lua_memory()
{
  grenton::runtime::HeapBackend backend = host_backend();
  backend.allocate = tiny_allocate;
  backend.reallocate = tiny_reallocate;
  grenton::runtime::LuaBudget budget(backend, 1u << 20);
  // The classes (CLU) are registered once per test binary.
  static const bool s_classes = test_support::register_all_classes();
  TEST_ASSERT_TRUE(s_classes);
  grenton::runtime::Vm vm;
  g_exhausted = false;
  TEST_ASSERT_TRUE(vm.open(&grenton::runtime::LuaBudget::alloc, &budget));
  const char *om = "CLU = OBJECT:new(0, 1, \"CLU\")\n"
                   "done = 0\n"
                   "function Handler(s, a) done = done + a[1] end\n"
                   "CLU:add_event(5, Handler)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om)));
  // Queued while memory is there; dispatched with the budget exhausted.
  grenton::runtime::raise_event_with_int(vm.state(), 0, 5, 7);
  g_exhausted = true;
  vm.run_events();
  g_exhausted = false;
  TEST_ASSERT_EQUAL_INT(1, vm.events_no_memory());
  TEST_ASSERT_EQUAL_INT(0, vm.dropped_events());
  TEST_ASSERT_TRUE(budget.failed() > 0);
  grenton::runtime::raise_event_with_int(vm.state(), 0, 5, 7);
  vm.run_events();
  char out[32] = {};
  const grenton::runtime::ReqReply reply = vm.eval("done", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("7", out);
  TEST_ASSERT_EQUAL_INT(1, vm.events_no_memory());
}

// A req: with no Lua memory for its coroutine is answered "error" (no abort()) and the event counter is untouched.
void test_req_without_lua_memory_answers_error()
{
  grenton::runtime::HeapBackend backend = host_backend();
  backend.allocate = tiny_allocate;
  backend.reallocate = tiny_reallocate;
  grenton::runtime::LuaBudget budget(backend, 1u << 20);
  grenton::runtime::Vm vm;
  g_exhausted = false;
  TEST_ASSERT_TRUE(vm.open(&grenton::runtime::LuaBudget::alloc, &budget));
  char out[32] = {};
  g_exhausted = true;
  vm.eval("1+1", out, sizeof out, nullptr, 0);
  g_exhausted = false;
  TEST_ASSERT_EQUAL_STRING("error", out);
  TEST_ASSERT_EQUAL_INT(0, vm.events_no_memory());
  const grenton::runtime::ReqReply next = vm.eval("1+1", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(next.kind));
  TEST_ASSERT_EQUAL_STRING("2", out);
}

// A Lua error outside any protected call reaches the panic hook with its text (lua_atpanic of open()).
void test_lua_panic_reaches_host_hook()
{
  grenton::runtime::Vm::set_panic_hook(&test_panic_hook);
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  g_panic_text[0] = '\0';
  if (setjmp(g_panic_jump) == 0)
  {
    lua_pushstring(vm.state(), "boom");
    lua_error(vm.state());
  }
  grenton::runtime::Vm::set_panic_hook(nullptr);
  TEST_ASSERT_EQUAL_STRING("boom", g_panic_text);
}

// A budget that admits the Lua state but not its libraries (a board at its internal-RAM script reserve, Z-515): open()
// fails and closes the state, the panic hook is not reached; with room the same Vm opens.
void test_open_without_memory_for_libraries_fails_without_panic()
{
  grenton::runtime::Vm::set_panic_hook(&test_panic_hook);
  g_panic_text[0] = '\0';
  grenton::runtime::LuaBudget small(host_backend(), 4096);
  {
    grenton::runtime::Vm vm;
    if (setjmp(g_panic_jump) == 0)
    {
      TEST_ASSERT_FALSE(vm.open(&grenton::runtime::LuaBudget::alloc, &small));
    }
    TEST_ASSERT_FALSE(vm.opened());
  }
  TEST_ASSERT_EQUAL_STRING("", g_panic_text);
  TEST_ASSERT_TRUE(small.denied() > 0);
  TEST_ASSERT_TRUE(small.peak() > 1000u);
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<std::uint32_t>(small.used()));
  grenton::runtime::LuaBudget room(host_backend(), 1u << 20);
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(&grenton::runtime::LuaBudget::alloc, &room));
  grenton::runtime::Vm::set_panic_hook(nullptr);
}

// While set, the test tick raises a Lua error.
bool g_tick_boom = false;

// Test tick: raises "tick boom" while g_tick_boom is set, else does nothing.
void boom_tick(lua_State *state)
{
  if (g_tick_boom)
  {
    luaL_error(state, "tick boom");
  }
}

// Unity hook: a failed assert longjmps out of the test and skips its inline restores, so reset the panic hook
// and the failure flags here to keep later tests independent.
void tearDown()
{
  grenton::runtime::Vm::set_panic_hook(nullptr);
  g_exhausted = false;
  g_tick_boom = false;
}

// Test internal handler: always raises a Lua error.
void boom_internal(lua_State *state, void *, const grenton::runtime::EventArgs &)
{
  luaL_error(state, "internal boom");
}

// Opens `vm` with the panic hook armed and loads a CLU object project.
void open_with_clu(grenton::runtime::Vm &vm)
{
  static const bool s_classes = test_support::register_all_classes();
  TEST_ASSERT_TRUE(s_classes);
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  const char *om = "CLU = OBJECT:new(0, 1, \"CLU\")\nanswer = 1\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om)));
}

// A client report whose global lookup raises (strict _G) is a failed host step: no report, counted, no panic.
void test_host_step_client_report_error_is_contained()
{
  grenton::runtime::Vm vm;
  open_with_clu(vm);
  char out[96] = {};
  vm.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,1,{\"answer\"})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("clientReport:1:{1}", out);
  vm.eval("setmetatable(_G, {__index = function(_, k) error('strict ' .. k) end})", out, sizeof out, nullptr, 0);
  vm.eval("rawset(_G, 'answer', nil)", out, sizeof out, nullptr, 0);
  grenton::runtime::Vm::set_panic_hook(&test_panic_hook);
  g_panic_text[0] = '\0';
  int sent = -1;
  if (setjmp(g_panic_jump) == 0)
  {
    grenton::runtime::Vm::ClientReport reports[1];
    grenton::runtime::note_client_poll(vm.state());
    sent = vm.poll_clients(reports, 1);
  }
  grenton::runtime::Vm::set_panic_hook(nullptr);
  TEST_ASSERT_EQUAL_STRING("", g_panic_text);
  TEST_ASSERT_EQUAL_INT(0, sent);
  TEST_ASSERT_EQUAL_UINT32(1, vm.host_step_errors());
  TEST_ASSERT_NOT_NULL(std::strstr(vm.last_host_step_error(), "strict answer"));
}

// A tick that raises is a failed host step: the error is counted with its text, the panel goes on.
void test_host_step_tick_error_is_contained()
{
  TEST_ASSERT_TRUE(grenton::runtime::register_tick(&boom_tick));
  grenton::runtime::Vm vm;
  open_with_clu(vm);
  grenton::runtime::Vm::set_panic_hook(&test_panic_hook);
  g_panic_text[0] = '\0';
  if (setjmp(g_panic_jump) == 0)
  {
    vm.advance(0);
    g_tick_boom = true;
    vm.advance(1000);
  }
  g_tick_boom = false;
  grenton::runtime::Vm::set_panic_hook(nullptr);
  TEST_ASSERT_EQUAL_STRING("", g_panic_text);
  TEST_ASSERT_TRUE(vm.host_step_errors() >= 1);
  TEST_ASSERT_NOT_NULL(std::strstr(vm.last_host_step_error(), "tick boom"));
}

// An internal event handler that raises is a failed host step; close() resets the counter and the text.
void test_host_step_internal_event_error_is_contained()
{
  grenton::runtime::Vm vm;
  open_with_clu(vm);
  grenton::runtime::Vm::set_panic_hook(&test_panic_hook);
  g_panic_text[0] = '\0';
  if (setjmp(g_panic_jump) == 0)
  {
    grenton::runtime::queue_internal_event(vm.state(), &boom_internal, nullptr);
    vm.run_events();
  }
  grenton::runtime::Vm::set_panic_hook(nullptr);
  TEST_ASSERT_EQUAL_STRING("", g_panic_text);
  TEST_ASSERT_EQUAL_UINT32(1, vm.host_step_errors());
  TEST_ASSERT_NOT_NULL(std::strstr(vm.last_host_step_error(), "internal boom"));
  vm.close();
  TEST_ASSERT_EQUAL_UINT32(0, vm.host_step_errors());
  TEST_ASSERT_EQUAL_STRING("", vm.last_host_step_error());
}

// Runs the tests of this suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_blocks_sum_into_used_and_peak_is_max);
  RUN_TEST(test_over_limit_is_denied_without_changing_used);
  RUN_TEST(test_free_reduces_used_by_osize);
  RUN_TEST(test_null_ptr_osize_is_not_a_size);
  RUN_TEST(test_failed_shrink_keeps_old_pointer_and_lowers_used);
  RUN_TEST(test_interpreter_survives_heap_limit);
  RUN_TEST(test_backend_failure_counted_apart_from_limit);
  RUN_TEST(test_event_refused_without_lua_memory);
  RUN_TEST(test_req_without_lua_memory_answers_error);
  RUN_TEST(test_lua_panic_reaches_host_hook);
  RUN_TEST(test_open_without_memory_for_libraries_fails_without_panic);
  RUN_TEST(test_host_step_client_report_error_is_contained);
  RUN_TEST(test_host_step_tick_error_is_contained);
  RUN_TEST(test_host_step_internal_event_error_is_contained);
  return UNITY_END();
}
