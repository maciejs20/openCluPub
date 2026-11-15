// Port bridge on the Lua side: how DIN / DOUT objects built by a real om.lua are found by
// (module SN, number within the class).  Scripts here are written in the F-36 format of
// docs/grenton.md: a module object `mm_<SN> = OBJECT:new(2, 0x<SN>, 0x<hwType>, "<snhex>")`
// followed by elements `OBJECT:new(<class>, mm_<SN>, <number>, "<name>")`.  The second half of
// the file covers the DIN event logic: which events a rise, a fall, a press of a given length
// and a held button produce, the TF-Bus gate of repeated levels, InputType and Inertion, and the DOUT methods with
// a time (CLU timer for SwitchOn, module deadline for Switch/SwitchOff) and the hidden DOUT features.
// Run: bash .claude/skills/openclu-coding/test.sh test_port_bridge

#include "class_catalog.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "io_din8/io_din8.h"
#include "req_eval.h"
#include "../../support/main_lua.h"

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace
{

// Last DOUT change reported through the injected callback.
struct DoutReport
{
  int calls = 0;
  std::uint32_t sn = 0;
  std::uint8_t number = 0;
  std::int32_t value = -1;
};

DoutReport s_dout;

// Host clock of the VM in the tests (ms); run_ms() moves it with the Lua timer.
std::uint32_t s_now = 0;

// Host clock hook for Vm::set_host.
std::uint32_t test_now()
{
  return s_now;
}

// Last Inertion byte reported through the injected callback and the number of resets.
struct InertiaReport
{
  int calls = 0;
  int resets = 0;
  std::uint32_t sn = 0;
  std::uint8_t number = 0;
  std::uint8_t byte = 0;
};

InertiaReport s_inertia;

// Inertion callback injected into io_din8; records the last report.
void record_inertia(std::uint32_t sn, std::uint8_t number, std::uint8_t byte)
{
  s_inertia.calls += 1;
  s_inertia.sn = sn;
  s_inertia.number = number;
  s_inertia.byte = byte;
}

// Inertion reset callback injected into io_din8; counts the resets.
void record_inertia_reset()
{
  s_inertia.resets += 1;
}

// Callback injected into io_din8; records the last report.
void record_dout(std::uint32_t sn, std::uint8_t number, std::int32_t value)
{
  s_dout.calls += 1;
  s_dout.sn = sn;
  s_dout.number = number;
  s_dout.value = value;
}

// Loads `om` into a fresh VM with the test host clock and returns true when the script ran.
bool load(grenton::runtime::Vm &vm, const char *om)
{
  if (!vm.open(nullptr, nullptr))
  {
    return false;
  }
  vm.set_host(&test_now, nullptr, 0);
  return test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr);
}

// Evaluates a Lua expression and returns its textual result in `out`.
void eval(grenton::runtime::Vm &vm, const char *expr, char (&out)[64])
{
  const grenton::runtime::ReqReply reply = vm.eval(expr, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
}

// Advances the VM clock by `ms` in 100 ms steps (the Lua timer step) so tick callbacks run; the host clock
// follows and the DOUT module deadlines are polled after every step, as the grenton task does.
void run_ms(grenton::runtime::Vm &vm, std::uint32_t &clock, std::uint32_t ms)
{
  for (std::uint32_t done = 0; done < ms; done += grenton::runtime::kLuaTimerStepMs)
  {
    clock += grenton::runtime::kLuaTimerStepMs;
    s_now = clock;
    vm.advance(clock);
    modules_objects::io_din8::poll_outputs(vm.state(), clock);
    vm.run_events();
  }
}


// Script that logs every DIN event of one DIN into the Lua string `log`:
// V = OnValueChange, N = OnSwitchOn, F = OnSwitchOff, S = OnShortPress, L = OnLongPress,
// H = OnHold, C = OnClick.  The DIN has module SN 0x10030001 and number 0.
const char *kDinLogScript =
    "mm_e = OBJECT:new(2, 0x10030001, 0x1e, \"10030001\")\n"
    "DIN_E = OBJECT:new(3, mm_e, 0, \"DIN_E\")\n"
    "log = \"\"\n"
    "function EvV() log = log .. \"V\" end\n"
    "function EvN() log = log .. \"N\" end\n"
    "function EvF() log = log .. \"F\" end\n"
    "function EvS() log = log .. \"S\" end\n"
    "function EvL() log = log .. \"L\" end\n"
    "function EvH() log = log .. \"H\" end\n"
    "function EvC() log = log .. \"C\" end\n"
    "DIN_E:add_event(0, EvV)\n"
    "DIN_E:add_event(1, EvN)\n"
    "DIN_E:add_event(2, EvF)\n"
    "DIN_E:add_event(3, EvS)\n"
    "DIN_E:add_event(4, EvL)\n"
    "DIN_E:add_event(5, EvH)\n"
    "DIN_E:add_event(6, EvC)\n";

// Posts one input event for the logging DIN.
void post_din(grenton::runtime::Vm &vm, bool value, std::uint8_t edges)
{
  modules_objects::io_din8::apply_din_input(vm.state(), 0x10030001u, 0, value, edges);
  vm.run_events();
}

// Clears the event log of the logging DIN.
void clear_log(grenton::runtime::Vm &vm)
{
  char out[64] = {};
  eval(vm, "(function() log = \"\" return 0 end)()", out);
}

// Asserts that the event log of the logging DIN equals `expected`.
void expect_log(grenton::runtime::Vm &vm, const char *expected)
{
  char out[64] = {};
  eval(vm, "log", out);
  TEST_ASSERT_EQUAL_STRING(expected, out);
}


// Presses the logging DIN, keeps it down for `ms`, and leaves it down.  The clock is advanced
// in timer steps, so the press time seen by the tick is exactly `ms`.
void press_and_hold(grenton::runtime::Vm &vm, std::uint32_t &clock, std::uint32_t ms)
{
  post_din(vm, true, 1);
  run_ms(vm, clock, ms);
}

// Loads the logging DIN script and arms the tick, returning the VM clock to continue from.
std::uint32_t load_din_log(grenton::runtime::Vm &vm)
{
  TEST_ASSERT_TRUE(load(vm, kDinLogScript));
  std::uint32_t clock = 1000;
  s_now = clock;
  vm.advance(clock); // arms the tick
  return clock;
}

// Sets a feature of the logging DIN from Lua.
void set_din_feature(grenton::runtime::Vm &vm, int feature, int value)
{
  char expr[64] = {};
  std::snprintf(expr, sizeof expr, "(function() DIN_E:set(%d, %d) return 0 end)()", feature, value);
  char out[64] = {};
  eval(vm, expr, out);
}

// Counts the occurrences of `letter` in the event log of the logging DIN.
int count_events(grenton::runtime::Vm &vm, char letter)
{
  char out[64] = {};
  eval(vm, "log", out);
  int n = 0;
  for (const char *c = out; *c != '\0'; ++c)
  {
    n += (*c == letter) ? 1 : 0;
  }
  return n;
}

} // namespace

// Unity hook: clears the recorded DOUT and Inertion reports and the clock, (re)injects the callbacks before each test.
void setUp()
{
  s_dout = DoutReport{};
  s_inertia = InertiaReport{};
  s_now = 0;
  modules_objects::io_din8::set_dout_change_cb(&record_dout);
  modules_objects::io_din8::set_din_inertia_cb(&record_inertia, &record_inertia_reset);
}

void tearDown() {}

// E1: the SN is taken from the module object (third argument of OBJECT:new), so a DIN with
// a non-zero number is found and gets Value and events.  Written as in a real om.lua.
void test_din_is_found_by_sn_of_module_object()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_370000846 = OBJECT:new(2, 0x1000a001, 0x1e, \"1000a001\")\n"
      "DOU4914 = OBJECT:new(4, mm_370000846, 3, \"DOU4914\")\n"
      "DIN8447 = OBJECT:new(3, mm_370000846, 5, \"DIN8447\")\n"
      "changes = 0\n"
      "function OnChange() changes = changes + 1 end\n"
      "DIN8447:add_event(0, OnChange)\n";
  TEST_ASSERT_TRUE(load(vm, om));
  char out[64] = {};
  eval(vm, "DIN8447:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("0", out);

  modules_objects::io_din8::apply_din_input(vm.state(), 0x1000a001u, 5, true, 1);
  vm.run_events();
  eval(vm, "DIN8447:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
  eval(vm, "changes", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// E1: two modules with different SN, same DIN number.  The event reaches only the DIN of
// the module whose SN was posted.
void test_two_modules_with_different_sn_are_separate()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_a = OBJECT:new(2, 0x1000b001, 0x1e, \"1000b001\")\n"
      "mm_b = OBJECT:new(2, 0x1000b002, 0x1e, \"1000b002\")\n"
      "DIN_A = OBJECT:new(3, mm_a, 2, \"DIN_A\")\n"
      "DIN_B = OBJECT:new(3, mm_b, 2, \"DIN_B\")\n";
  TEST_ASSERT_TRUE(load(vm, om));
  char out[64] = {};

  modules_objects::io_din8::apply_din_input(vm.state(), 0x1000b002u, 2, true, 1);
  vm.run_events();
  eval(vm, "DIN_A:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  eval(vm, "DIN_B:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("1", out);

  modules_objects::io_din8::apply_din_input(vm.state(), 0x1000b001u, 2, true, 1);
  vm.run_events();
  eval(vm, "DIN_A:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// E1: an input for a number that no DIN object has is ignored; neighbours keep their value.
void test_din_number_without_object_is_ignored()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_c = OBJECT:new(2, 0x1000c001, 0x1e, \"1000c001\")\n"
      "DIN_C = OBJECT:new(3, mm_c, 4, \"DIN_C\")\n";
  TEST_ASSERT_TRUE(load(vm, om));
  char out[64] = {};
  modules_objects::io_din8::apply_din_input(vm.state(), 0x1000c001u, 6, true, 1);
  vm.run_events();
  modules_objects::io_din8::apply_din_input(vm.state(), 0x1000c0ffu, 4, true, 1);
  vm.run_events();
  eval(vm, "DIN_C:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
}

// E1: a DOUT change reports the SN of the module object and the number within the class.
void test_dout_change_reports_sn_and_number()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_d = OBJECT:new(2, 0x1000d001, 0x1e, \"1000d001\")\n"
      "DOU_D = OBJECT:new(4, mm_d, 6, \"DOU_D\")\n";
  TEST_ASSERT_TRUE(load(vm, om));
  char out[64] = {};
  eval(vm, "DOU_D:execute(1, 0)", out);
  TEST_ASSERT_EQUAL_INT(1, s_dout.calls);
  TEST_ASSERT_EQUAL_UINT32(0x1000d001u, s_dout.sn);
  TEST_ASSERT_EQUAL_UINT8(6, s_dout.number);
  TEST_ASSERT_EQUAL_INT32(1, s_dout.value);
}

// Every DOUT Value write reaches the bridge, also an equal one (the CLU sends SETOUT / CLROUT on every set).
void test_dout_equal_writes_give_two_callbacks()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_d = OBJECT:new(2, 0x1000d002, 0x1e, \"1000d002\")\n"
      "DOU_D = OBJECT:new(4, mm_d, 2, \"DOU_D\")\n";
  TEST_ASSERT_TRUE(load(vm, om));
  char out[64] = {};
  eval(vm, "DOU_D:execute(1, 0)", out);
  eval(vm, "DOU_D:execute(1, 0)", out);
  TEST_ASSERT_EQUAL_INT(2, s_dout.calls);
  TEST_ASSERT_EQUAL_INT32(1, s_dout.value);
}

// After a reload, OnInit's set(0, 0) on an output that was on reaches the bridge with 0 (it used to be swallowed).
void test_dout_reload_then_set_zero_gives_callback()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_d = OBJECT:new(2, 0x1000d003, 0x1e, \"1000d003\")\n"
      "DOU_D = OBJECT:new(4, mm_d, 1, \"DOU_D\")\n";
  TEST_ASSERT_TRUE(load(vm, om));
  char out[64] = {};
  eval(vm, "(function() DOU_D:set(0, 1) return 0 end)()", out);
  TEST_ASSERT_EQUAL_INT(1, s_dout.calls);
  TEST_ASSERT_TRUE(load(vm, om));
  eval(vm, "(function() DOU_D:set(0, 0) return 0 end)()", out);
  TEST_ASSERT_EQUAL_INT(2, s_dout.calls);
  TEST_ASSERT_EQUAL_UINT32(0x1000d003u, s_dout.sn);
  TEST_ASSERT_EQUAL_UINT8(1, s_dout.number);
  TEST_ASSERT_EQUAL_INT32(0, s_dout.value);
}

// E1: an element whose third argument is a plain number (old test fixture) has no module
// object and therefore no SN; the bridge neither delivers to it nor reports its changes.
void test_element_without_module_object_is_not_bridged()
{
  grenton::runtime::Vm vm;
  const char *om =
      "DIN_N = OBJECT:new(3, 0x1000e001, 0, \"DIN_N\")\n"
      "DOU_N = OBJECT:new(4, 0x1000e001, 0, \"DOU_N\")\n";
  TEST_ASSERT_TRUE(load(vm, om));
  char out[64] = {};
  modules_objects::io_din8::apply_din_input(vm.state(), 0x1000e001u, 0, true, 1);
  vm.run_events();
  modules_objects::io_din8::apply_din_input(vm.state(), 0u, 0, true, 1);
  vm.run_events();
  eval(vm, "DIN_N:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  eval(vm, "DOU_N:execute(1, 0)", out);
  TEST_ASSERT_EQUAL_INT(0, s_dout.calls);
}

// E3: loading scripts many times in a row leaves no stale bindings.  The old SN of the first
// script is not found any more, the SN of the last script is.  100 loads of two elements
// each is far more than the old fixed slot table (80 entries) could hold.
void test_repeated_loads_leave_no_stale_bindings()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  const char *first =
      "mm_a = OBJECT:new(2, 0x1000f001, 0x1e, \"1000f001\")\n"
      "DIN_A = OBJECT:new(3, mm_a, 1, \"DIN_A\")\n"
      "DOU_A = OBJECT:new(4, mm_a, 1, \"DOU_A\")\n";
  for (int i = 0; i < 100; ++i)
  {
    TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, first, std::strlen(first), nullptr, 0, nullptr));
  }
  char out[64] = {};
  modules_objects::io_din8::apply_din_input(vm.state(), 0x1000f001u, 1, true, 1);
  vm.run_events();
  eval(vm, "DIN_A:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
  eval(vm, "DOU_A:execute(1, 0)", out);
  TEST_ASSERT_EQUAL_INT(1, s_dout.calls);
  TEST_ASSERT_EQUAL_UINT32(0x1000f001u, s_dout.sn);

  // A different script: the SN of the first one must no longer reach anything.
  const char *second =
      "mm_b = OBJECT:new(2, 0x1000f002, 0x1e, \"1000f002\")\n"
      "DIN_B = OBJECT:new(3, mm_b, 1, \"DIN_B\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, second, std::strlen(second), nullptr, 0, nullptr));
  modules_objects::io_din8::apply_din_input(vm.state(), 0x1000f001u, 1, true, 1);
  vm.run_events();
  eval(vm, "DIN_B:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  modules_objects::io_din8::apply_din_input(vm.state(), 0x1000f002u, 1, true, 1);
  vm.run_events();
  eval(vm, "DIN_B:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// E3: a button held at the moment of a reload does not leave a press counter behind.  In the
// new script the same slot number holds another DIN with OnHold configured; it must not fire
// OnHold on its own, only after it is pressed itself.
void test_reload_drops_din_press_counter()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  const char *first =
      "mm_a = OBJECT:new(2, 0x10010001, 0x1e, \"10010001\")\n"
      "DIN_A = OBJECT:new(3, mm_a, 1, \"DIN_A\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, first, std::strlen(first), nullptr, 0, nullptr));
  std::uint32_t clock = 1000;
  vm.advance(clock); // arms the tick
  modules_objects::io_din8::apply_din_input(vm.state(), 0x10010001u, 1, true, 1);
  vm.run_events();
  run_ms(vm, clock, 300);

  const char *second =
      "mm_b = OBJECT:new(2, 0x10010002, 0x1e, \"10010002\")\n"
      "DIN_B = OBJECT:new(3, mm_b, 1, \"DIN_B\")\n"
      "DIN_B:set(2, 1000)\n"
      "DIN_B:set(3, 500)\n"
      "holds = 0\n"
      "function OnHold() holds = holds + 1 end\n"
      "DIN_B:add_event(5, OnHold)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, second, std::strlen(second), nullptr, 0, nullptr));
  run_ms(vm, clock, 3000);
  char out[64] = {};
  eval(vm, "holds", out);
  TEST_ASSERT_EQUAL_STRING("0", out);

  modules_objects::io_din8::apply_din_input(vm.state(), 0x10010002u, 1, true, 1);
  vm.run_events();
  run_ms(vm, clock, 1500);
  eval(vm, "holds > 0", out);
  TEST_ASSERT_EQUAL_STRING("true", out);
}

// E3: a DOUT auto-off timer armed before a reload does not fire in the new script.  The same
// slot number holds a DIN there, set to 1 by an input; a stale timer would force it to 0.
void test_reload_drops_dout_auto_off_timer()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  const char *first =
      "mm_a = OBJECT:new(2, 0x10020001, 0x1e, \"10020001\")\n"
      "DOU_A = OBJECT:new(4, mm_a, 0, \"DOU_A\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, first, std::strlen(first), nullptr, 0, nullptr));
  std::uint32_t clock = 1000;
  vm.advance(clock); // arms the tick
  char out[64] = {};
  eval(vm, "DOU_A:execute(1, 500)", out);

  const char *second =
      "mm_b = OBJECT:new(2, 0x10020002, 0x1e, \"10020002\")\n"
      "DIN_B = OBJECT:new(3, mm_b, 0, \"DIN_B\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, second, std::strlen(second), nullptr, 0, nullptr));
  modules_objects::io_din8::apply_din_input(vm.state(), 0x10020002u, 0, true, 1);
  vm.run_events();
  run_ms(vm, clock, 1000);
  eval(vm, "DIN_B:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// E5: a normal rise fires OnValueChange and OnSwitchOn, nothing else.
void test_din_input_rise_events()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(load(vm, kDinLogScript));
  post_din(vm, true, 1);
  expect_log(vm, "VN");
}

// E5, Z-20: a fall right after a rise (press time 0) fires OnValueChange(0), OnClick and then
// OnSwitchOff (lDinClass_SendOnChangeEvents order).
void test_din_input_fall_events()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(load(vm, kDinLogScript));
  post_din(vm, true, 1);
  clear_log(vm);
  post_din(vm, false, 1);
  expect_log(vm, "VCF");
}

// TF-Bus gate (TFBus_2_0_ActionDIN): the same level 1 again gives nothing; one press only.
void test_din_input_same_one_is_gated()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(load(vm, kDinLogScript));
  post_din(vm, true, 1);
  post_din(vm, true, 1);
  post_din(vm, true, 3);
  expect_log(vm, "VN");
}

// TF-Bus gate: true, false, false gives one press and one release.
void test_din_input_same_zero_after_release_is_gated()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(load(vm, kDinLogScript));
  post_din(vm, true, 1);
  post_din(vm, false, 1);
  post_din(vm, false, 1);
  expect_log(vm, "VNVCF");
}

// E5, Z-26: the same value 0 on a DIN that never had a state-change report (not INITIALIZED)
// changes nothing.
void test_din_input_same_zero_not_initialized_is_silent()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(load(vm, kDinLogScript));
  post_din(vm, false, 1);
  expect_log(vm, "");
}

// Z-26: the edge count no longer matters: two merged edges on a DIN that is not INITIALIZED
// change nothing either, and the next report still counts as the first one.
void test_din_input_same_zero_not_initialized_ignores_edges()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(load(vm, kDinLogScript));
  post_din(vm, false, 2);
  expect_log(vm, "");
  post_din(vm, false, 1);
  expect_log(vm, "");
  char out[64] = {};
  eval(vm, "DIN_E:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
}

// The stored masked bit is reset at every Lua load: after a reload a first 0 gives nothing, a first 1 gives
// OnValueChange(1) and OnSwitchOn (a DIN that is not INITIALIZED stays silent on 0 as well).
void test_din_input_reload_resets_gate()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(load(vm, kDinLogScript));
  post_din(vm, true, 1);
  post_din(vm, false, 1);
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, kDinLogScript, std::strlen(kDinLogScript), nullptr, 0,
                                              nullptr));
  post_din(vm, false, 1);
  expect_log(vm, "");
  post_din(vm, true, 1);
  expect_log(vm, "VN");
  TEST_ASSERT_EQUAL_INT(2, s_inertia.resets);
}

// InputType 1 (hidden feature 7) on DIN 3 after a press and a release: the stored bit becomes 1 (~0 & 1), so a
// raw 1 (masked 8) passes the gate, is inverted to 0 and, Value being 0 on an INITIALIZED DIN, replays a press of
// length 0 (the same-value branch of lDinClass_Isr).
void test_din_input_type_one_reaches_same_value_branch()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_i = OBJECT:new(2, 0x10050001, 0x1e, \"10050001\")\n"
      "DIN_I = OBJECT:new(3, mm_i, 3, \"DIN_I\")\n"
      "log = \"\"\n"
      "DIN_I:add_event(0, function() log = log .. \"V\" end)\n"
      "DIN_I:add_event(1, function() log = log .. \"N\" end)\n"
      "DIN_I:add_event(2, function() log = log .. \"F\" end)\n"
      "DIN_I:add_event(6, function() log = log .. \"C\" end)\n";
  TEST_ASSERT_TRUE(load(vm, om));
  modules_objects::io_din8::apply_din_input(vm.state(), 0x10050001u, 3, true, 1);
  vm.run_events();
  modules_objects::io_din8::apply_din_input(vm.state(), 0x10050001u, 3, false, 1);
  vm.run_events();
  char out[64] = {};
  eval(vm, "(function() DIN_I:set(7, 1) log = \"\" return DIN_I:get(7) end)()", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
  modules_objects::io_din8::apply_din_input(vm.state(), 0x10050001u, 3, true, 1);
  vm.run_events();
  eval(vm, "log", out);
  TEST_ASSERT_EQUAL_STRING("VNVCF", out);
  eval(vm, "DIN_I:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
}

// InputType 1 on a fresh DIN 0: the stored bit becomes 1, so a raw 1 is gated and a raw 0 passes as level 1.
void test_din_input_type_one_inverts_level()
{
  grenton::runtime::Vm vm;
  load_din_log(vm);
  set_din_feature(vm, 7, 1);
  clear_log(vm);
  post_din(vm, true, 1);
  expect_log(vm, "");
  post_din(vm, false, 1);
  expect_log(vm, "VN");
}

// E5: a different value is a normal transition whatever the edge count: here 0 -> 1 with
// three edges gives a single rise (full cycles before the last edge are not replayed, Z-21).
void test_din_input_different_value_is_normal_transition()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(load(vm, kDinLogScript));
  post_din(vm, true, 3);
  expect_log(vm, "VN");
  clear_log(vm);
  post_din(vm, false, 3);
  expect_log(vm, "VCF");
}

// OnValueChange gets the value as its int argument: 1 on the press, 0 on the release.
void test_din_on_value_change_argument()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_e = OBJECT:new(2, 0x10030001, 0x1e, \"10030001\")\n"
      "DIN_E = OBJECT:new(3, mm_e, 0, \"DIN_E\")\n"
      "args = \"\"\n"
      "DIN_E:add_event(0, function(s, a) args = args .. tostring(a[1]) end)\n";
  TEST_ASSERT_TRUE(load(vm, om));
  post_din(vm, true, 1);
  post_din(vm, false, 1);
  char out[64] = {};
  eval(vm, "args", out);
  TEST_ASSERT_EQUAL_STRING("10", out);
}

// E6: OnValueChange comes on the rise and on the fall, once each.
void test_din_on_value_change_on_both_edges()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  press_and_hold(vm, clock, 100);
  TEST_ASSERT_EQUAL_INT(1, count_events(vm, 'V'));
  post_din(vm, false, 1);
  TEST_ASSERT_EQUAL_INT(2, count_events(vm, 'V'));
}

// E6: OnSwitchOn comes only on the rise.
void test_din_on_switch_on_only_on_rise()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  press_and_hold(vm, clock, 100);
  TEST_ASSERT_EQUAL_INT(1, count_events(vm, 'N'));
  post_din(vm, false, 1);
  TEST_ASSERT_EQUAL_INT(1, count_events(vm, 'N'));
}

// E6: OnSwitchOff comes only on the fall, and Value is 0 after it.
void test_din_on_switch_off_only_on_fall()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  press_and_hold(vm, clock, 100);
  TEST_ASSERT_EQUAL_INT(0, count_events(vm, 'F'));
  post_din(vm, false, 1);
  TEST_ASSERT_EQUAL_INT(1, count_events(vm, 'F'));
  char out[64] = {};
  eval(vm, "DIN_E:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
}

// E6, Z-20: a press of 700 ms (counter 700 < 751) ends with OnClick only.
void test_din_press_of_700_ms_gives_click_only()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  press_and_hold(vm, clock, 700);
  clear_log(vm);
  post_din(vm, false, 1);
  expect_log(vm, "VCF");
}

// E6, Z-20: a press of 800 ms (counter >= 751) is a short press, without OnClick.
void test_din_press_of_800_ms_gives_short_press()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  press_and_hold(vm, clock, 800);
  clear_log(vm);
  post_din(vm, false, 1);
  expect_log(vm, "VSF");
}

// E6, Z-20: a press of exactly 2000 ms is still a short press (counter > 2000 is long).
void test_din_press_of_2000_ms_gives_short_press()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  press_and_hold(vm, clock, 2000);
  clear_log(vm);
  post_din(vm, false, 1);
  expect_log(vm, "VSF");
}

// E6, Z-20: a press of 2100 ms is a long press: no OnShortPress and no OnClick.
void test_din_press_of_2100_ms_gives_long_press()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  press_and_hold(vm, clock, 2100);
  clear_log(vm);
  post_din(vm, false, 1);
  expect_log(vm, "VLF");
}

// E6: OnHold with the default features (HoldDelay 1000, HoldInterval 500): nothing before
// 1000 ms, the first event at 1000 ms.
void test_din_on_hold_first_event_after_hold_delay()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  press_and_hold(vm, clock, 900);
  TEST_ASSERT_EQUAL_INT(0, count_events(vm, 'H'));
  run_ms(vm, clock, 100);
  TEST_ASSERT_EQUAL_INT(1, count_events(vm, 'H'));
}

// E6: after the first OnHold the next ones come every HoldInterval: 1000, 1500, 2000, 2500 ms.
void test_din_on_hold_repeats_every_hold_interval()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  press_and_hold(vm, clock, 1400);
  TEST_ASSERT_EQUAL_INT(1, count_events(vm, 'H'));
  run_ms(vm, clock, 100);
  TEST_ASSERT_EQUAL_INT(2, count_events(vm, 'H'));
  run_ms(vm, clock, 400);
  TEST_ASSERT_EQUAL_INT(2, count_events(vm, 'H'));
  run_ms(vm, clock, 100);
  TEST_ASSERT_EQUAL_INT(3, count_events(vm, 'H'));
  run_ms(vm, clock, 500);
  TEST_ASSERT_EQUAL_INT(4, count_events(vm, 'H'));
}

// E6: OnHold stops at release and a new press starts the count from zero.
void test_din_on_hold_stops_at_release_and_restarts()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  press_and_hold(vm, clock, 1000);
  post_din(vm, false, 1);
  run_ms(vm, clock, 3000);
  TEST_ASSERT_EQUAL_INT(1, count_events(vm, 'H'));
  press_and_hold(vm, clock, 900);
  TEST_ASSERT_EQUAL_INT(1, count_events(vm, 'H'));
  run_ms(vm, clock, 100);
  TEST_ASSERT_EQUAL_INT(2, count_events(vm, 'H'));
}

// E6: HoldDelay is rounded to the timer step like ROUND_INT_TO does (half up): 1040 -> 1000,
// so the first event still comes at 1000 ms.
void test_din_on_hold_delay_rounds_down()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  set_din_feature(vm, 2, 1040);
  press_and_hold(vm, clock, 1000);
  TEST_ASSERT_EQUAL_INT(1, count_events(vm, 'H'));
}

// E6: HoldDelay 1050 rounds up to 1100: no event at 1000 ms, the first one at 1100 ms.
void test_din_on_hold_delay_rounds_up()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  set_din_feature(vm, 2, 1050);
  press_and_hold(vm, clock, 1000);
  TEST_ASSERT_EQUAL_INT(0, count_events(vm, 'H'));
  run_ms(vm, clock, 100);
  TEST_ASSERT_EQUAL_INT(1, count_events(vm, 'H'));
}

// E6: HoldInterval 240 rounds down to 200: events at 1000, 1200, 1400 ms.
void test_din_on_hold_interval_rounds_down()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  set_din_feature(vm, 3, 240);
  press_and_hold(vm, clock, 1400);
  TEST_ASSERT_EQUAL_INT(3, count_events(vm, 'H'));
}

// E6: HoldInterval 250 rounds up to 300: events at 1000 and 1300 ms, none at 1200 or 1400.
void test_din_on_hold_interval_rounds_up()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  set_din_feature(vm, 3, 250);
  press_and_hold(vm, clock, 1200);
  TEST_ASSERT_EQUAL_INT(1, count_events(vm, 'H'));
  run_ms(vm, clock, 100);
  TEST_ASSERT_EQUAL_INT(2, count_events(vm, 'H'));
  run_ms(vm, clock, 100);
  TEST_ASSERT_EQUAL_INT(2, count_events(vm, 'H'));
}

// E6: a HoldInterval that rounds to 0 (here 40) gives only the first OnHold; the CLU's
// remainder of a division by 0 equals the dividend, so later steps never match.
void test_din_on_hold_interval_rounding_to_zero_fires_once()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  set_din_feature(vm, 3, 40);
  press_and_hold(vm, clock, 3000);
  TEST_ASSERT_EQUAL_INT(1, count_events(vm, 'H'));
}

// E6: a DIN that is not pressed never produces OnHold.
void test_din_on_hold_not_fired_without_press()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_din_log(vm);
  run_ms(vm, clock, 5000);
  expect_log(vm, "");
}

// Z-98: the CLU has no DOUT arm pool limit (lBaseClass_restoreBaseValueAfter uses a per-item
// OS timer, F-76).  Verify that 20 simultaneous DOUT arms (> the old kMaxDoutArms = 16) all
// expire and switch off correctly.
void test_dout_arm_beyond_16_all_fire()
{
  grenton::runtime::Vm vm;
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));

  // Build a script with 20 DOUT objects across a single module (SN 0x20001000, numbers 0-19).
  char om[2048];
  int len = std::snprintf(om, sizeof om, "mm_x = OBJECT:new(2, 0x20001000, 0x1e, \"20001000\")\n");
  for (int i = 0; i < 20; ++i)
  {
    len += std::snprintf(om + len, sizeof om - static_cast<std::size_t>(len),
                         "D%d = OBJECT:new(4, mm_x, %d, \"D%d\")\n", i, i, i);
  }
  len += std::snprintf(om + len, sizeof om - static_cast<std::size_t>(len),
                       "offs = 0\n"
                       "function count() offs = offs + 1 end\n");
  for (int i = 0; i < 20; ++i)
  {
    len += std::snprintf(om + len, sizeof om - static_cast<std::size_t>(len),
                         "D%d:add_event(2, count)\n", i); // OnSwitchOff
  }
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, static_cast<std::size_t>(len), nullptr, 0, nullptr));

  std::uint32_t clock = 1000;
  vm.advance(clock); // arms the tick

  // Switch all 20 DOUTs on with a 200 ms auto-off.  Old code would silently drop arms 17-20.
  char out[64] = {};
  for (int i = 0; i < 20; ++i)
  {
    char cmd[32];
    std::snprintf(cmd, sizeof cmd, "D%d:execute(1, 200)", i);
    eval(vm, cmd, out);
  }

  // After 300 ms all auto-off timers should have fired.
  run_ms(vm, clock, 300);

  eval(vm, "offs", out);
  TEST_ASSERT_EQUAL_STRING("20", out); // all 20 switched off, no arm was lost
}

// Script that logs every DOUT event of one DOUT into the Lua string `dlog`: V<arg> =
// OnValueChange with its int argument, N = OnSwitchOn, F = OnSwitchOff.
const char *kDoutLogScript =
    "mm_t = OBJECT:new(2, 0x10040001, 0x1e, \"10040001\")\n"
    "DOU_T = OBJECT:new(4, mm_t, 0, \"DOU_T\")\n"
    "dlog = \"\"\n"
    "DOU_T:add_event(0, function(s, a) dlog = dlog .. \"V\" .. tostring(a[1]) end)\n"
    "DOU_T:add_event(1, function() dlog = dlog .. \"N\" end)\n"
    "DOU_T:add_event(2, function() dlog = dlog .. \"F\" end)\n";

// Loads the DOUT log script, arms the tick and runs `setup` (Lua statements) and one tick (the module report of the
// setup, P-6) before the log is cleared; returns the VM clock.
std::uint32_t load_dout_log(grenton::runtime::Vm &vm, const char *setup)
{
  TEST_ASSERT_TRUE(load(vm, kDoutLogScript));
  std::uint32_t clock = 1000;
  s_now = clock;
  vm.advance(clock); // arms the tick
  char expr[96] = {};
  std::snprintf(expr, sizeof expr, "(function() %s return 0 end)()", setup);
  char out[64] = {};
  eval(vm, expr, out);
  run_ms(vm, clock, grenton::runtime::kLuaTimerStepMs);
  eval(vm, "(function() dlog = \"\" return 0 end)()", out);
  return clock;
}

// Inertion 500: stored as an integer and its byte 50 goes to the module with the DIN SN and number; an equal value
// is sent again (the IO_MODULE_DIN_8 refills its window).
void test_din_inertion_sends_byte_every_set()
{
  grenton::runtime::Vm vm;
  load_din_log(vm);
  set_din_feature(vm, 1, 500);
  TEST_ASSERT_EQUAL_INT(1, s_inertia.calls);
  TEST_ASSERT_EQUAL_UINT32(0x10030001u, s_inertia.sn);
  TEST_ASSERT_EQUAL_UINT8(0, s_inertia.number);
  TEST_ASSERT_EQUAL_UINT8(50, s_inertia.byte);
  set_din_feature(vm, 1, 500);
  TEST_ASSERT_EQUAL_INT(2, s_inertia.calls);
  char out[64] = {};
  eval(vm, "DIN_E:get(1)", out);
  TEST_ASSERT_EQUAL_STRING("500", out);
}

// Inertion casts like the CLU: 1500.7 → 1500 (integer), -60 → 0, 2560 → byte 0; a level passes at once (the
// panel has no filter of its own; the ESP32 plugin filters the pin like the module).
void test_din_inertion_casts_and_no_panel_filter()
{
  grenton::runtime::Vm vm;
  load_din_log(vm);
  char out[64] = {};
  eval(vm, "(function() DIN_E:set(1, 1500.7) return DIN_E:get(1) end)()", out);
  TEST_ASSERT_EQUAL_STRING("1500", out);
  TEST_ASSERT_EQUAL_UINT8(150, s_inertia.byte);
  eval(vm, "(function() DIN_E:set(1, -60) return DIN_E:get(1) end)()", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  set_din_feature(vm, 1, 2560);
  TEST_ASSERT_EQUAL_UINT8(0, s_inertia.byte);
  clear_log(vm);
  post_din(vm, true, 1);
  expect_log(vm, "VN");
}

// Runs a DOUT call (expression) from Lua.
void dout_call(grenton::runtime::Vm &vm, const char *call)
{
  char expr[96] = {};
  std::snprintf(expr, sizeof expr, "(function() %s return 0 end)()", call);
  char out[64] = {};
  eval(vm, expr, out);
}

// Asserts the DOUT event log and Value.
void expect_dout(grenton::runtime::Vm &vm, const char *log, const char *value)
{
  char out[64] = {};
  eval(vm, "dlog", out);
  TEST_ASSERT_EQUAL_STRING(log, out);
  eval(vm, "DOU_T:get(0)", out);
  TEST_ASSERT_EQUAL_STRING(value, out);
}

// Z-51: Switch(t) from off switches on now and back off after t; both changes fire events.
void test_dout_switch_with_time_returns()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_dout_log(vm, "");
  dout_call(vm, "DOU_T:execute(0, 300)");
  // The module switches now; Value and the events follow its report on the next tick (P-6).
  expect_dout(vm, "", "0");
  run_ms(vm, clock, 100);
  expect_dout(vm, "V1N", "1");
  run_ms(vm, clock, 200);
  expect_dout(vm, "V1N", "1");
  run_ms(vm, clock, 100);
  expect_dout(vm, "V1NV0F", "0");
}

// Z-51: Switch(t) from on switches off now and back on after t.
void test_dout_switch_with_time_from_on()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_dout_log(vm, "DOU_T:execute(1, 0)");
  dout_call(vm, "DOU_T:execute(0, 200)");
  run_ms(vm, clock, 300);
  expect_dout(vm, "V0FV1N", "1");
}

// Z-501: SwitchOff(t) from on switches off and the module switches it on after t.
void test_dout_switch_off_with_time_returns()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_dout_log(vm, "DOU_T:execute(1, 0)");
  dout_call(vm, "DOU_T:execute(2, 500)");
  run_ms(vm, clock, 500);
  expect_dout(vm, "V0F", "0");
  run_ms(vm, clock, 100);
  expect_dout(vm, "V0FV1N", "1");
}

// Z-51: SwitchOn(t) on an output that is already on switches it OFF after t like the CLU (base value
// CLROUT): only the OFF events.
void test_dout_switch_on_with_time_when_on_switches_off()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_dout_log(vm, "DOU_T:execute(1, 0)");
  dout_call(vm, "DOU_T:execute(1, 200)");
  run_ms(vm, clock, 1000);
  expect_dout(vm, "V0F", "0");
}

// Z-501: the return value per method – SwitchOn always OFF, Switch the state before, SwitchOff always ON.
void test_dout_return_value_per_method()
{
  using modules_objects::io_din8::dout_return_value;
  TEST_ASSERT_EQUAL_INT(0, dout_return_value(1, 1));
  TEST_ASSERT_EQUAL_INT(0, dout_return_value(1, 0));
  TEST_ASSERT_EQUAL_INT(1, dout_return_value(0, 1));
  TEST_ASSERT_EQUAL_INT(0, dout_return_value(0, 0));
  TEST_ASSERT_EQUAL_INT(1, dout_return_value(2, 1));
  TEST_ASSERT_EQUAL_INT(1, dout_return_value(2, 0));
}

// Z-501: the module time is (t / 10) & 0xFFFFFF in 10 ms: 5 → 0 (permanent), 3000 → 3000, 3005 → 3000,
// 167772160 → 0, 167772170 → 10.
void test_dout_module_time()
{
  using modules_objects::io_din8::dout_module_time_ms;
  TEST_ASSERT_EQUAL_UINT32(0u, dout_module_time_ms(5u));
  TEST_ASSERT_EQUAL_UINT32(3000u, dout_module_time_ms(3000u));
  TEST_ASSERT_EQUAL_UINT32(3000u, dout_module_time_ms(3005u));
  TEST_ASSERT_EQUAL_UINT32(0u, dout_module_time_ms(167772160u));
  TEST_ASSERT_EQUAL_UINT32(10u, dout_module_time_ms(167772170u));
}

// Z-501: SwitchOff(3000) on an output that is off: nothing now, ON after 3 s (module BLINK mode 0).
void test_dout_switch_off_with_time_when_off_switches_on()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_dout_log(vm, "");
  dout_call(vm, "DOU_T:execute(2, 3000)");
  run_ms(vm, clock, 3000);
  expect_dout(vm, "", "0");
  run_ms(vm, clock, 100);
  expect_dout(vm, "V1N", "1");
}

// Z-501: Switch(5) has module time 0: the toggle is permanent.
void test_dout_switch_short_time_is_permanent()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_dout_log(vm, "");
  dout_call(vm, "DOU_T:execute(0, 5)");
  run_ms(vm, clock, 1000);
  expect_dout(vm, "V1N", "1");
}

// Z-501: the module deadline has ms resolution: Switch(250) returns at 250 ms, not at the next 100 ms tick, and
// outputs_left_ms() tells the grenton task how long it may sleep.
void test_dout_module_deadline_ms_resolution()
{
  grenton::runtime::Vm vm;
  load_dout_log(vm, "");
  dout_call(vm, "DOU_T:execute(0, 250)");
  TEST_ASSERT_EQUAL_UINT32(250u, modules_objects::io_din8::outputs_left_ms(vm.state(), 1100u));
  vm.run_events();
  modules_objects::io_din8::poll_outputs(vm.state(), 1349u);
  vm.run_events();
  // The module switched on at the call; its report arrives with the next tick (P-6).
  expect_dout(vm, "", "0");
  grenton::runtime::run_ticks(vm.state());
  vm.run_events();
  expect_dout(vm, "V1N", "1");
  modules_objects::io_din8::poll_outputs(vm.state(), 1350u);
  vm.run_events();
  expect_dout(vm, "V1N", "1");
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, modules_objects::io_din8::outputs_left_ms(vm.state(), 1350u));
  grenton::runtime::run_ticks(vm.state());
  vm.run_events();
  expect_dout(vm, "V1NV0F", "0");
  vm.run_events();
}

// Hidden DOUT features: VoltageType (3) 5 → 2 (SIGNAL), 1 stays, execute(3, 0) → 0; VoltageValue (4) 12.5, 0 →
// CLU DefaultVoltageValue (0 without a CLU object); Power (5) 0.0 and read-only; Frequency (8) the CLU value (0).
void test_dout_hidden_voltage_features()
{
  grenton::runtime::Vm vm;
  load_dout_log(vm, "");
  char out[64] = {};
  eval(vm, "(function() DOU_T:set(3, 5) return DOU_T:get(3) end)()", out);
  TEST_ASSERT_EQUAL_STRING("2", out);
  eval(vm, "(function() DOU_T:set(3, 1) return DOU_T:get(3) end)()", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
  eval(vm, "(function() DOU_T:execute(3, 0) return DOU_T:get(3) end)()", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  eval(vm, "(function() DOU_T:set(4, 12.5) return DOU_T:get(4) end)()", out);
  TEST_ASSERT_EQUAL_STRING("12.50", out);
  eval(vm, "(function() DOU_T:execute(4, 0) return DOU_T:get(4) end)()", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  eval(vm, "(function() DOU_T:set(5, 3) return DOU_T:get(5) end)()", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  eval(vm, "DOU_T:get(8)", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
}

// Hidden Overload (7): stored as (float)(v * 10), read as / 10; OnOverload (event 3) when Power 0 > overload, so a
// negative value raises it and a positive one does not.
void test_dout_overload_event()
{
  grenton::runtime::Vm vm;
  load_dout_log(vm, "");
  char out[64] = {};
  eval(vm, "(function() ov = 0 DOU_T:add_event(3, function() ov = ov + 1 end) DOU_T:set(7, 5) return ov end)()",
       out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  eval(vm, "DOU_T:get(7)", out);
  TEST_ASSERT_EQUAL_STRING("5", out);
  // The event runs from the queue after the call (A-45 withdrawn), so the count is read by the next request.
  eval(vm, "(function() DOU_T:set(7, -1) return ov end)()", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  eval(vm, "ov", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// Z-51: SwitchOn(t) from off returns to off after t.
void test_dout_switch_on_with_time_returns_off()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_dout_log(vm, "");
  dout_call(vm, "DOU_T:execute(1, 100)");
  run_ms(vm, clock, 200);
  expect_dout(vm, "V1NV0F", "0");
}

// Z-51: t = 0 is permanent for all three methods.
void test_dout_time_zero_is_permanent()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_dout_log(vm, "");
  dout_call(vm, "DOU_T:execute(0, 0)");
  run_ms(vm, clock, 1000);
  expect_dout(vm, "V1N", "1");
  dout_call(vm, "DOU_T:execute(2, 0)");
  run_ms(vm, clock, 1000);
  expect_dout(vm, "V1NV0F", "0");
}

// Z-51: a new call cancels the pending return; its own "before" state is the current one.
void test_dout_new_call_cancels_pending_return()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_dout_log(vm, "");
  dout_call(vm, "DOU_T:execute(1, 300)");
  run_ms(vm, clock, 100);
  dout_call(vm, "DOU_T:execute(2, 0)");
  run_ms(vm, clock, 1000);
  expect_dout(vm, "V1NV0F", "0");
}

// Z-51: a Value write cancels the pending return as well.
void test_dout_value_write_cancels_pending_return()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_dout_log(vm, "");
  dout_call(vm, "DOU_T:execute(0, 300)");
  dout_call(vm, "DOU_T:set(0, 1)");
  run_ms(vm, clock, 1000);
  expect_dout(vm, "V1N", "1");
}

// Z-51: a negative time is taken as uint32 like the CLU cast: -1 is 4294967295 ms, so the
// output does not come back within 10 s.
void test_dout_negative_time_is_huge()
{
  grenton::runtime::Vm vm;
  std::uint32_t clock = load_dout_log(vm, "");
  dout_call(vm, "DOU_T:execute(1, -1)");
  run_ms(vm, clock, 10000);
  expect_dout(vm, "V1N", "1");
}

// Unity entry point.
int main()
{
  if (!test_support::register_all_classes())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_din_is_found_by_sn_of_module_object);
  RUN_TEST(test_din_inertion_sends_byte_every_set);
  RUN_TEST(test_din_inertion_casts_and_no_panel_filter);
  RUN_TEST(test_two_modules_with_different_sn_are_separate);
  RUN_TEST(test_din_number_without_object_is_ignored);
  RUN_TEST(test_dout_change_reports_sn_and_number);
  RUN_TEST(test_dout_equal_writes_give_two_callbacks);
  RUN_TEST(test_dout_reload_then_set_zero_gives_callback);
  RUN_TEST(test_element_without_module_object_is_not_bridged);
  RUN_TEST(test_repeated_loads_leave_no_stale_bindings);
  RUN_TEST(test_reload_drops_din_press_counter);
  RUN_TEST(test_reload_drops_dout_auto_off_timer);
  RUN_TEST(test_din_input_rise_events);
  RUN_TEST(test_din_input_fall_events);
  RUN_TEST(test_din_input_same_one_is_gated);
  RUN_TEST(test_din_input_same_zero_after_release_is_gated);
  RUN_TEST(test_din_input_same_zero_not_initialized_is_silent);
  RUN_TEST(test_din_input_same_zero_not_initialized_ignores_edges);
  RUN_TEST(test_din_input_reload_resets_gate);
  RUN_TEST(test_din_input_type_one_reaches_same_value_branch);
  RUN_TEST(test_din_input_type_one_inverts_level);
  RUN_TEST(test_din_input_different_value_is_normal_transition);
  RUN_TEST(test_din_on_value_change_argument);
  RUN_TEST(test_din_on_value_change_on_both_edges);
  RUN_TEST(test_din_on_switch_on_only_on_rise);
  RUN_TEST(test_din_on_switch_off_only_on_fall);
  RUN_TEST(test_din_press_of_700_ms_gives_click_only);
  RUN_TEST(test_din_press_of_800_ms_gives_short_press);
  RUN_TEST(test_din_press_of_2000_ms_gives_short_press);
  RUN_TEST(test_din_press_of_2100_ms_gives_long_press);
  RUN_TEST(test_din_on_hold_first_event_after_hold_delay);
  RUN_TEST(test_din_on_hold_repeats_every_hold_interval);
  RUN_TEST(test_din_on_hold_stops_at_release_and_restarts);
  RUN_TEST(test_din_on_hold_delay_rounds_down);
  RUN_TEST(test_din_on_hold_delay_rounds_up);
  RUN_TEST(test_din_on_hold_interval_rounds_down);
  RUN_TEST(test_din_on_hold_interval_rounds_up);
  RUN_TEST(test_din_on_hold_interval_rounding_to_zero_fires_once);
  RUN_TEST(test_din_on_hold_not_fired_without_press);
  RUN_TEST(test_dout_arm_beyond_16_all_fire);
  RUN_TEST(test_dout_switch_with_time_returns);
  RUN_TEST(test_dout_switch_with_time_from_on);
  RUN_TEST(test_dout_switch_off_with_time_returns);
  RUN_TEST(test_dout_switch_on_with_time_when_on_switches_off);
  RUN_TEST(test_dout_return_value_per_method);
  RUN_TEST(test_dout_module_time);
  RUN_TEST(test_dout_switch_off_with_time_when_off_switches_on);
  RUN_TEST(test_dout_switch_short_time_is_permanent);
  RUN_TEST(test_dout_module_deadline_ms_resolution);
  RUN_TEST(test_dout_hidden_voltage_features);
  RUN_TEST(test_dout_overload_event);
  RUN_TEST(test_dout_switch_on_with_time_returns_off);
  RUN_TEST(test_dout_time_zero_is_permanent);
  RUN_TEST(test_dout_new_call_cancels_pending_return);
  RUN_TEST(test_dout_value_write_cancels_pending_return);
  RUN_TEST(test_dout_negative_time_is_huge);
  return UNITY_END();
}
