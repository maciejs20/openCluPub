// Tests for event handler arguments (sender and event_args): Z-91 / F-72.
//
// The CLU calls every event handler with two arguments: sender (light userdata whose
// tostring matches the global object) and an optional event_args table.  Events with
// EVENT_ARGS_INT pass {1 = integer_value}; events with EVENT_ARGS_NONE pass no table.
// Sources: overview.md 8.2, 8.3, 13.4; useful-source.c:4837, 4962.
// Run: bash .claude/skills/openclu-coding/test.sh test_event_sender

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

// Loads `om` into a fresh VM and returns true when the script ran without error.
bool load(grenton::runtime::Vm &vm, const char *om)
{
  return vm.open(nullptr, nullptr) &&
         test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr);
}

// Evaluates a Lua expression and copies the textual result into `out`.
void eval(grenton::runtime::Vm &vm, const char *expr, char (&out)[128])
{
  const grenton::runtime::ReqReply reply = vm.eval(expr, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value),
                        static_cast<int>(reply.kind));
}

} // namespace

void setUp() {}
void tearDown() {}

// R-1: DIN OnChange handler receives sender (userdata) as first argument.
// sender == nil would mean the panel did not push one.
void test_din_onchange_handler_receives_sender()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_a = OBJECT:new(2, 0x20010001, 0x1e, \"20010001\")\n"
      "DIN1 = OBJECT:new(3, mm_a, 0, \"DIN1\")\n"
      "got_sender_type = \"nil\"\n"
      "function OnChange(sender, ea) got_sender_type = type(sender) end\n"
      "DIN1:add_event(0, OnChange)\n";
  TEST_ASSERT_TRUE(load(vm, om));
  modules_objects::io_din8::apply_din_input(vm.state(), 0x20010001u, 0, true, 1);
  vm.run_events();
  char out[128] = {};
  eval(vm, "got_sender_type", out);
  TEST_ASSERT_EQUAL_STRING("userdata", out);
}

// R-2: DIN OnChange: tostring(sender) == tostring(DIN1) (same light-userdata address, F-72).
void test_din_onchange_sender_tostring_matches_global()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_b = OBJECT:new(2, 0x20020001, 0x1e, \"20020001\")\n"
      "DIN2 = OBJECT:new(3, mm_b, 0, \"DIN2\")\n"
      "sender_str = \"none\"\n"
      "function OnChange(sender, ea) sender_str = tostring(sender) end\n"
      "DIN2:add_event(0, OnChange)\n";
  TEST_ASSERT_TRUE(load(vm, om));
  modules_objects::io_din8::apply_din_input(vm.state(), 0x20020001u, 0, true, 1);
  vm.run_events();
  char sender_buf[128] = {};
  char global_buf[128] = {};
  eval(vm, "sender_str", sender_buf);
  eval(vm, "tostring(DIN2)", global_buf);
  TEST_ASSERT_EQUAL_STRING(global_buf, sender_buf);
}

// R-3: DIN OnChange event_args is a table with key 1 holding the new value (1 on rise).
void test_din_onchange_event_args_value_on_rise()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_c = OBJECT:new(2, 0x20030001, 0x1e, \"20030001\")\n"
      "DIN3 = OBJECT:new(3, mm_c, 0, \"DIN3\")\n"
      "got_args_type = \"nil\"\n"
      "got_val = -1\n"
      "function OnChange(sender, ea)\n"
      "  got_args_type = type(ea)\n"
      "  if type(ea) == \"table\" then got_val = ea[1] end\n"
      "end\n"
      "DIN3:add_event(0, OnChange)\n";
  TEST_ASSERT_TRUE(load(vm, om));
  modules_objects::io_din8::apply_din_input(vm.state(), 0x20030001u, 0, true, 1);
  vm.run_events();
  char out[128] = {};
  eval(vm, "got_args_type", out);
  TEST_ASSERT_EQUAL_STRING("table", out);
  eval(vm, "got_val", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// R-4: DIN OnChange event_args[1] == 0 on fall (value goes to 0).
void test_din_onchange_event_args_value_on_fall()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_d = OBJECT:new(2, 0x20040001, 0x1e, \"20040001\")\n"
      "DIN4 = OBJECT:new(3, mm_d, 0, \"DIN4\")\n"
      "val_list = {}\n"
      "function OnChange(sender, ea)\n"
      "  val_list[#val_list + 1] = (type(ea) == \"table\") and ea[1] or -1\n"
      "end\n"
      "DIN4:add_event(0, OnChange)\n";
  TEST_ASSERT_TRUE(load(vm, om));
  // Rise then fall: two OnChange events.
  modules_objects::io_din8::apply_din_input(vm.state(), 0x20040001u, 0, true, 1);
  vm.run_events();
  modules_objects::io_din8::apply_din_input(vm.state(), 0x20040001u, 0, false, 1);
  vm.run_events();
  char out[128] = {};
  eval(vm, "val_list[1]", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
  eval(vm, "val_list[2]", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
}

// R-5: DIN events without args (OnSwitchOn) pass sender but no event_args table (nil).
void test_din_nosender_events_receive_no_args_table()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_e = OBJECT:new(2, 0x20050001, 0x1e, \"20050001\")\n"
      "DIN5 = OBJECT:new(3, mm_e, 0, \"DIN5\")\n"
      "switchon_ea_type = \"unset\"\n"
      "function OnSwitchOn(sender, ea) switchon_ea_type = type(ea) end\n"
      "DIN5:add_event(1, OnSwitchOn)\n";
  TEST_ASSERT_TRUE(load(vm, om));
  modules_objects::io_din8::apply_din_input(vm.state(), 0x20050001u, 0, true, 1);
  vm.run_events();
  char out[128] = {};
  eval(vm, "switchon_ea_type", out);
  // EVENT_ARGS_NONE: no table pushed; Lua receives nil (overview.md 13.4).
  TEST_ASSERT_EQUAL_STRING("nil", out);
}

// R-6: DOUT OnChange handler receives sender (userdata) and event_args table {1 = value}.
// The DOUT value is set in the main script body (lua_pcall context, not a coroutine) so
// spawn_fn is called from the correct context.  Goes through write_dout →
// apply_dout_value → raise_event_with_int (useful-source.c:4962, F-72).
void test_dout_onchange_handler_receives_sender_and_args()
{
  grenton::runtime::Vm vm;
  // Set the DOUT value in the main script body to fire the event from the main state context.
  const char *om =
      "mm_f = OBJECT:new(2, 0x20060001, 0x1e, \"20060001\")\n"
      "DOU1 = OBJECT:new(4, mm_f, 0, \"DOU1\")\n"
      "got_sender_type = \"nil\"\n"
      "got_args_val = -1\n"
      "function OnChange(sender, ea)\n"
      "  got_sender_type = type(sender)\n"
      "  if type(ea) == \"table\" then got_args_val = ea[1] end\n"
      "end\n"
      "DOU1:add_event(0, OnChange)\n"
      "DOU1:set(0, 1)\n";
  TEST_ASSERT_TRUE(load(vm, om));
  // The DOUT Value and its events follow the module report on the next 100 ms tick (P-6).
  test_support::run_on_init(vm);
  char out[128] = {};
  eval(vm, "got_sender_type", out);
  TEST_ASSERT_EQUAL_STRING("userdata", out);
  eval(vm, "got_args_val", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// R-7: DOUT tostring(sender) == tostring(DOU2) for OnChange.
void test_dout_onchange_sender_tostring_matches_global()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_g = OBJECT:new(2, 0x20070001, 0x1e, \"20070001\")\n"
      "DOU2 = OBJECT:new(4, mm_g, 0, \"DOU2\")\n"
      "sender_str = \"none\"\n"
      "function OnChange(sender, ea) sender_str = tostring(sender) end\n"
      "DOU2:add_event(0, OnChange)\n"
      "DOU2:set(0, 1)\n";
  TEST_ASSERT_TRUE(load(vm, om));
  // The DOUT Value and its events follow the module report on the next 100 ms tick (P-6).
  test_support::run_on_init(vm);
  char sender_buf[128] = {};
  char global_buf[128] = {};
  eval(vm, "sender_str", sender_buf);
  eval(vm, "tostring(DOU2)", global_buf);
  TEST_ASSERT_EQUAL_STRING(global_buf, sender_buf);
}

// R-8: Old handler (0 params) still fires without error: backward-compatible call (Z-91).
// Lua ignores extra arguments, so existing handlers with no declared params keep working.
void test_old_handler_with_no_params_still_fires()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_h = OBJECT:new(2, 0x20080001, 0x1e, \"20080001\")\n"
      "DIN6 = OBJECT:new(3, mm_h, 0, \"DIN6\")\n"
      "fired = 0\n"
      "function OldHandler() fired = fired + 1 end\n"
      "DIN6:add_event(0, OldHandler)\n";
  TEST_ASSERT_TRUE(load(vm, om));
  modules_objects::io_din8::apply_din_input(vm.state(), 0x20080001u, 0, true, 1);
  vm.run_events();
  char out[128] = {};
  eval(vm, "fired", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// R-9: One handler for two DINs: tostring(sender) identifies which DIN fired.
// Mirrors the production pattern from user.lua of a real installation.
void test_one_handler_for_two_dins_identified_by_sender()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_i = OBJECT:new(2, 0x20090001, 0x1e, \"20090001\")\n"
      "DIN_A = OBJECT:new(3, mm_i, 0, \"DIN_A\")\n"
      "DIN_B = OBJECT:new(3, mm_i, 1, \"DIN_B\")\n"
      "map = {}\n"
      "map[tostring(DIN_A)] = \"DIN_A\"\n"
      "map[tostring(DIN_B)] = \"DIN_B\"\n"
      "last_name = \"none\"\n"
      "function CommonHandler(sender, ea)\n"
      "  local name = map[tostring(sender)]\n"
      "  if name then last_name = name end\n"
      "end\n"
      "DIN_A:add_event(0, CommonHandler)\n"
      "DIN_B:add_event(0, CommonHandler)\n";
  TEST_ASSERT_TRUE(load(vm, om));

  // Fire DIN_A: expects "DIN_A".
  modules_objects::io_din8::apply_din_input(vm.state(), 0x20090001u, 0, true, 1);
  vm.run_events();
  char out[128] = {};
  eval(vm, "last_name", out);
  TEST_ASSERT_EQUAL_STRING("DIN_A", out);

  // Fire DIN_B: expects "DIN_B".
  modules_objects::io_din8::apply_din_input(vm.state(), 0x20090001u, 1, true, 1);
  vm.run_events();
  eval(vm, "last_name", out);
  TEST_ASSERT_EQUAL_STRING("DIN_B", out);
}

// R-10: DIN OnChange event_args[1] matches the current Value feature.
// This mirrors the relationship the CLU documents: event_args[1] is the new value.
void test_din_onchange_args_matches_value_feature()
{
  grenton::runtime::Vm vm;
  const char *om =
      "mm_j = OBJECT:new(2, 0x200a0001, 0x1e, \"200a0001\")\n"
      "DIN7 = OBJECT:new(3, mm_j, 0, \"DIN7\")\n"
      "args_val = -1\n"
      "feature_val = -1\n"
      "function OnChange(sender, ea)\n"
      "  if type(ea) == \"table\" then args_val = ea[1] end\n"
      "  feature_val = DIN7:get(0)\n"
      "end\n"
      "DIN7:add_event(0, OnChange)\n";
  TEST_ASSERT_TRUE(load(vm, om));
  modules_objects::io_din8::apply_din_input(vm.state(), 0x200a0001u, 0, true, 1);
  vm.run_events();
  char out[128] = {};
  eval(vm, "args_val", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
  eval(vm, "feature_val", out);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// DOUT Switch / SwitchOn / SwitchOff need the time: without it a Lua error "number expected, got no value" and the
// output stays off (lDoutClass_Switch ann:119932, Z-843); with a time it switches as before.
void test_dout_switch_without_time_is_error()
{
  grenton::runtime::Vm vm;
  const char *om = "mm_h = OBJECT:new(2, 0x20060003, 0x1e, \"20060003\")\n"
                   "DOU3 = OBJECT:new(4, mm_h, 0, \"DOU3\")\n";
  TEST_ASSERT_TRUE(load(vm, om));
  char out[128] = {};
  for (const char *m : {"0", "1", "2"})
  {
    char expr[96];
    std::snprintf(expr, sizeof expr, "select(2, pcall(DOU3.execute, DOU3, %s))", m);
    eval(vm, expr, out);
    TEST_ASSERT_NOT_NULL(std::strstr(out, "number expected, got no value"));
  }
  test_support::run_on_init(vm);
  eval(vm, "DOU3:get(0)", out);
  TEST_ASSERT_EQUAL_STRING("0", out);
  // With the time the call is taken (the switch itself: test_static_engine and the io8 suites).
  eval(vm, "tostring(pcall(DOU3.execute, DOU3, 1, 0))", out);
  TEST_ASSERT_EQUAL_STRING("true", out);
  // Other methods read no time argument.
  eval(vm, "DOU3:execute(7)", out);
  TEST_ASSERT_EQUAL_STRING("nil", out);
}

// Unity entry point: registers all plugins and runs the test suite.
int main()
{
  if (!test_support::register_all_classes())
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_dout_switch_without_time_is_error);
  RUN_TEST(test_din_onchange_handler_receives_sender);
  RUN_TEST(test_din_onchange_sender_tostring_matches_global);
  RUN_TEST(test_din_onchange_event_args_value_on_rise);
  RUN_TEST(test_din_onchange_event_args_value_on_fall);
  RUN_TEST(test_din_nosender_events_receive_no_args_table);
  RUN_TEST(test_dout_onchange_handler_receives_sender_and_args);
  RUN_TEST(test_dout_onchange_sender_tostring_matches_global);
  RUN_TEST(test_old_handler_with_no_params_still_fires);
  RUN_TEST(test_one_handler_for_two_dins_identified_by_sender);
  RUN_TEST(test_din_onchange_args_matches_value_feature);
  return UNITY_END();
}
