// Unit tests for the GATE ALARM command checks and encoding (lib/clu/clu_bewave_map/src/bewave_command.h).
// Run: bash .claude/skills/openclu-coding/test.sh test_bewave_command

#include "bewave_command.h"

#include <unity.h>

#include <cstring>

using namespace bewave_map;

namespace
{

// Input that passes every check for `a` on `k` (all switches on, codes "1234").
CheckInput ok(Action a, TargetKind k)
{
  CheckInput in;
  in.action = a;
  in.kind = k;
  in.switches = {true, true, true, true};
  in.local_code = "1234";
  in.user_password = "1234";
  in.admin_password = "9999";
  in.connected = true;
  in.has_source = true;
  in.queue_full = false;
  return in;
}

} // namespace

// Nothing to reset.
void setUp()
{
}

// Nothing to release.
void tearDown()
{
}

// Every check passes: Accepted, no error.
void test_accepted()
{
  TEST_ASSERT_EQUAL(CommandResult::Accepted, check(ok(Action::Arm, TargetKind::Zone)));
  TEST_ASSERT_EQUAL(LinkError::None, error_of(CommandResult::Accepted));
}

// Arm needs gate_alarm_arm only.
void test_switch_arm()
{
  CheckInput in = ok(Action::Arm, TargetKind::Zone);
  in.switches = {false, true, true, true};
  TEST_ASSERT_EQUAL(CommandResult::SwitchOff, check(in));
  in.switches = {true, false, false, false};
  TEST_ASSERT_EQUAL(CommandResult::Accepted, check(in));
}

// Disarm needs gate_alarm_disarm only.
void test_switch_disarm()
{
  CheckInput in = ok(Action::Disarm, TargetKind::Zone);
  in.switches = {true, false, true, true};
  TEST_ASSERT_EQUAL(CommandResult::SwitchOff, check(in));
  in.switches = {false, true, false, false};
  TEST_ASSERT_EQUAL(CommandResult::Accepted, check(in));
}

// Device outputs need gate_alarm_outputs (on and off).
void test_switch_outputs()
{
  CheckInput in = ok(Action::SwitchOn, TargetKind::Output);
  in.switches = {true, true, false, true};
  TEST_ASSERT_EQUAL(CommandResult::SwitchOff, check(in));
  in.action = Action::SwitchOff;
  TEST_ASSERT_EQUAL(CommandResult::SwitchOff, check(in));
  in.switches = {false, false, true, false};
  TEST_ASSERT_EQUAL(CommandResult::Accepted, check(in));
}

// Scenes need gate_alarm_scenes and gate_alarm_outputs.
void test_scenes_need_both_switches()
{
  CheckInput in = ok(Action::SwitchOn, TargetKind::Scene);
  in.switches = {false, false, true, false};
  TEST_ASSERT_EQUAL(CommandResult::SwitchOff, check(in));
  in.switches = {false, false, false, true};
  TEST_ASSERT_EQUAL(CommandResult::SwitchOff, check(in));
  in.switches = {false, false, true, true};
  TEST_ASSERT_EQUAL(CommandResult::Accepted, check(in));
}

// Switch off maps to LastError 5.
void test_switch_off_error_5()
{
  TEST_ASSERT_EQUAL(LinkError::Refused, error_of(CommandResult::SwitchOff));
}

// UserPassword "_" uses the AdminPassword.
void test_underscore_uses_admin_password()
{
  CheckInput in = ok(Action::Arm, TargetKind::Zone);
  in.user_password = "_";
  in.admin_password = "1234";
  TEST_ASSERT_EQUAL(CommandResult::Accepted, check(in));
  in.admin_password = "1111";
  TEST_ASSERT_EQUAL(CommandResult::CodeMismatch, check(in));
}

// A differing effective code: CodeMismatch, LastError 1 (text comparison: "01234" ≠ "1234").
void test_code_mismatch()
{
  CheckInput in = ok(Action::Arm, TargetKind::Zone);
  in.user_password = "01234";
  TEST_ASSERT_EQUAL(CommandResult::CodeMismatch, check(in));
  TEST_ASSERT_EQUAL(LinkError::Code, error_of(CommandResult::CodeMismatch));
}

// No local code: every command refused with LastError 1, even with matching empty codes.
void test_no_local_code()
{
  CheckInput in = ok(Action::Arm, TargetKind::Zone);
  in.local_code = "";
  in.user_password = "";
  TEST_ASSERT_EQUAL(CommandResult::NoLocalCode, check(in));
  TEST_ASSERT_EQUAL(LinkError::Code, error_of(CommandResult::NoLocalCode));
}

// State 0: dropped, LastError 4.
void test_state_0_dropped()
{
  CheckInput in = ok(Action::Arm, TargetKind::Zone);
  in.connected = false;
  TEST_ASSERT_EQUAL(CommandResult::Dropped, check(in));
  TEST_ASSERT_EQUAL(LinkError::Dropped, error_of(CommandResult::Dropped));
}

// Target without source (missing, outside range, "+" in the name: decided by the caller): LastError 6.
void test_no_source()
{
  CheckInput in = ok(Action::SwitchOn, TargetKind::Output);
  in.has_source = false;
  TEST_ASSERT_EQUAL(CommandResult::NoSource, check(in));
  TEST_ASSERT_EQUAL(LinkError::NoSource, error_of(CommandResult::NoSource));
}

// Queue full: LastError 5.
void test_queue_full()
{
  CheckInput in = ok(Action::Arm, TargetKind::Zone);
  in.queue_full = true;
  TEST_ASSERT_EQUAL(CommandResult::QueueFull, check(in));
  TEST_ASSERT_EQUAL(LinkError::Refused, error_of(CommandResult::QueueFull));
}

// Order: switch before code, code before State, State before source, source before queue.
void test_check_order()
{
  CheckInput in = ok(Action::Arm, TargetKind::Zone);
  in.switches = {};
  in.local_code = "";
  in.connected = false;
  in.has_source = false;
  in.queue_full = true;
  TEST_ASSERT_EQUAL(CommandResult::SwitchOff, check(in));
  in.switches.arm = true;
  TEST_ASSERT_EQUAL(CommandResult::NoLocalCode, check(in));
  in.local_code = "1234";
  TEST_ASSERT_EQUAL(CommandResult::Dropped, check(in));
  in.connected = true;
  TEST_ASSERT_EQUAL(CommandResult::NoSource, check(in));
  in.has_source = true;
  TEST_ASSERT_EQUAL(CommandResult::QueueFull, check(in));
}

// Scene SwitchOff: Ignored before every check, no error, no payload.
void test_scene_switch_off_sends_nothing()
{
  CheckInput in = ok(Action::SwitchOff, TargetKind::Scene);
  in.switches = {};
  in.connected = false;
  TEST_ASSERT_EQUAL(CommandResult::Ignored, check(in));
  TEST_ASSERT_EQUAL(LinkError::None, error_of(CommandResult::Ignored));
  TEST_ASSERT_NULL(payload(Action::SwitchOff, TargetKind::Scene));
}

// Exact payloads.
void test_payloads()
{
  TEST_ASSERT_EQUAL_STRING("{\"on_off\":1}", payload(Action::SwitchOn, TargetKind::Output));
  TEST_ASSERT_EQUAL_STRING("{\"on_off\":0}", payload(Action::SwitchOff, TargetKind::Output));
  TEST_ASSERT_EQUAL_STRING("{\"action\":\"ARM\"}", payload(Action::Arm, TargetKind::Zone));
  TEST_ASSERT_EQUAL_STRING("{\"action\":\"DISARM\"}", payload(Action::Disarm, TargetKind::Zone));
  TEST_ASSERT_EQUAL_STRING("{\"action\":\"START\"}", payload(Action::SwitchOn, TargetKind::Scene));
}

// Combinations without a payload.
void test_payload_none()
{
  TEST_ASSERT_NULL(payload(Action::SwitchOn, TargetKind::Zone));
  TEST_ASSERT_NULL(payload(Action::Arm, TargetKind::Output));
  TEST_ASSERT_NULL(payload(Action::Arm, TargetKind::Scene));
}

// Exact topics with the full current name.
void test_topics()
{
  char buf[128];
  TEST_ASSERT_TRUE(target_topic(TargetKind::Output, "hubSub", 11, "", buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("hubSub/devices/11/rx", buf);
  TEST_ASSERT_TRUE(target_topic(TargetKind::Zone, "hubSub", 0, "Noc częściowy", buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("hubSub/alarms/Noc częściowy/rx", buf);
  TEST_ASSERT_TRUE(target_topic(TargetKind::Scene, "hubSub", 0, "Scena 01", buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("hubSub/scenes/Scena 01/rx", buf);
}

// A topic that does not fit: false.
void test_topic_too_long()
{
  char buf[10];
  TEST_ASSERT_FALSE(target_topic(TargetKind::Scene, "hubSub", 0, "Scena 01", buf, sizeof(buf)));
}

// Runs the command tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_accepted);
  RUN_TEST(test_switch_arm);
  RUN_TEST(test_switch_disarm);
  RUN_TEST(test_switch_outputs);
  RUN_TEST(test_scenes_need_both_switches);
  RUN_TEST(test_switch_off_error_5);
  RUN_TEST(test_underscore_uses_admin_password);
  RUN_TEST(test_code_mismatch);
  RUN_TEST(test_no_local_code);
  RUN_TEST(test_state_0_dropped);
  RUN_TEST(test_no_source);
  RUN_TEST(test_queue_full);
  RUN_TEST(test_check_order);
  RUN_TEST(test_scene_switch_off_sends_nothing);
  RUN_TEST(test_payloads);
  RUN_TEST(test_payload_none);
  RUN_TEST(test_topics);
  RUN_TEST(test_topic_too_long);
  return UNITY_END();
}
