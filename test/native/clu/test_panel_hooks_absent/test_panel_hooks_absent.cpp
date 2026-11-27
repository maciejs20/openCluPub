// Native tests of a Lua project with SmartPanel (PANEL) objects on a board without the SmartPanel feature: the
// SMART_PANEL_FM_4 module is refused by devices.json, so it is never on openClu's module list, and the panel hooks
// (input queue, snapshot, thermostat page, LCD wake) are not installed.  Without the PANEL classes such a project does
// not load at all; with the class catalogue registered (and no hooks) it loads like on a CLU whose module is off the
// bus (A-10): the module object exists with Connected = false and the PANEL objects keep working as Lua objects.
// The tests run in order: the first one sees the catalogue without the SmartPanel classes.
// Run: bash .claude/skills/openclu-coding/test.sh test_panel_hooks_absent

#include "clu_builtin.h"
#include "clu_registry.h"
#include "req_eval.h"
#include "smartpanel_objects.h"
#include "../../support/main_lua.h"

#include <unity.h>

#include <cstdint>
#include <cstring>

namespace
{

// om.lua of an installation with one SmartPanel: module object, PANEL, two pages, a button, both sensors and
// OnInit-time feature writes and events, as the Object Manager generates them.
const char *kOm =
    "mm = OBJECT:new(2, 0xABCD, 0x03, \"ABCD\")\n"
    "PAN = OBJECT:new(29, mm, \"PAN0001\")\n"
    "P1 = OBJECT:new(19, mm, 1, \"PAG0001\")\n"
    "P2 = OBJECT:new(19, mm, 2, \"PAG0002\")\n"
    "PB = OBJECT:new(30, mm, 0, \"PBU0001\")\n"
    "ST = OBJECT:new(20, mm, \"PST0001\")\n"
    "SL = OBJECT:new(21, mm, \"PSL0001\")\n"
    "P1:set(0, 1)\n"
    "P2:set(0, 1)\n"
    "PB:set(4, \"lamp\")\n"
    "changes = 0\n"
    "PAN:add_event(5, function() changes = changes + 1 end)\n";

// Module list of a board without the SmartPanel feature: the SmartPanel module type is refused, nothing answers.
bool no_module_known(std::uint32_t, std::uint32_t, void *)
{
  return false;
}

// Monotonic clock of the task-loop passes (ms); advanced by the test.
std::uint32_t s_now = 1000;

// Host clock for the Vm: the test-controlled time.
std::uint32_t test_clock()
{
  return s_now;
}

// Evaluates `body` in `vm` and checks a Value answer equal to `expect`.
void expect_eval(grenton::runtime::Vm &vm, const char *body, const char *expect)
{
  char out[256] = {};
  const grenton::runtime::ReqReply reply = vm.eval(body, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind),
                                body);
  TEST_ASSERT_EQUAL_STRING_MESSAGE(expect, out, body);
}

// Opens `vm` with the module list of a board without SmartPanel; returns the result of loading kOm.
bool load_project(grenton::runtime::Vm &vm)
{
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  vm.set_module_known(&no_module_known, nullptr);
  return test_support::load_scripts(vm, "", 0, kOm, std::strlen(kOm), &test_clock, 0, nullptr);
}

} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Built-in classes only: OBJECT:new of a PANEL class gives nil (unknown class, F-41), so the first PANEL feature
// write fails and the project does not load - the reason the class catalogue is registered on every board.
void test_without_panel_classes_the_project_fails()
{
  TEST_ASSERT_TRUE(clu_builtin::register_all(nullptr, 0));
  grenton::runtime::Vm vm;
  TEST_ASSERT_FALSE(load_project(vm));
}

// Class catalogue registered, hooks not installed: the project loads, the module object is off the list
// (Connected false, counted on the dashboard), the PANEL objects are real objects (no stubs).
void test_catalogue_without_hooks_loads_like_module_absent()
{
  static constexpr clu_registry::Registration kExtra[] = {smartpanel::register_plugin};
  TEST_ASSERT_TRUE(clu_builtin::register_all(kExtra, sizeof kExtra / sizeof kExtra[0]));
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(load_project(vm));
  expect_eval(vm, "mm:get(0)", "false");
  expect_eval(vm, "type(PAN) .. type(P1) .. type(PB) .. type(ST) .. type(SL)",
              "userdatauserdatauserdatauserdatauserdata");
  expect_eval(vm, "PB:get(4)", "lamp");
  TEST_ASSERT_EQUAL_INT(0, vm.stub_count());
  TEST_ASSERT_EQUAL_INT(1, vm.missing_modules());
  TEST_ASSERT_EQUAL_STRING("moduły spoza listy 1", vm.load_diag());
}

// Task-loop passes with the hooks absent: OnInit, timers and a PANEL method (SetPageNr) run without the panel side
// (no LCD wake, no snapshot, no input), and the page change event fires in Lua (once at the start, once for
// SetPageNr).
void test_task_loop_runs_without_hooks()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(load_project(vm));
  test_support::run_on_init(vm);
  for (int i = 0; i < 20; ++i)
  {
    s_now += 50;
    vm.advance(s_now);
    vm.run_events();
  }
  expect_eval(vm, "changes", "1");
  expect_eval(vm, "PAN:execute(22, 2)", "nil");
  vm.run_events();
  expect_eval(vm, "PAN:get(17)", "2");
  expect_eval(vm, "changes", "2");
}

// Runs the suite.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_without_panel_classes_the_project_fails);
  RUN_TEST(test_catalogue_without_hooks_loads_like_module_absent);
  RUN_TEST(test_task_loop_runs_without_hooks);
  return UNITY_END();
}
