// Integration tests of the GATE ALARM alarm port over the beWave mapper (lib/clu/clu_gate_alarm_bridge) with the
// captured hub fixtures: the values the Satel objects read through gate_alarm_objects and a command round trip.
// Run: bash .claude/skills/openclu-coding/test.sh test_gate_alarm_bridge

#include "gate_alarm_bridge.h"
#include "../../support/bewave_fixture.h"

#include <unity.h>

#include <memory>
#include <string>

using namespace bewave_map;
namespace gao = gate_alarm_objects;

namespace
{

constexpr std::uint32_t kQuiet = 2000;

std::unique_ptr<Mapper> g_m;

// Mapper as the firmware makes it: cfg times, board plan of the KC868-A2v3, every switch on, local code "1234".
std::unique_ptr<Mapper> make()
{
  MapperConfig cfg;
  cfg.live_timeout_ms = 93000;
  cfg.quiet_ms = kQuiet;
  cfg.unconfirmed_ms = 5000;
  cfg.queue_depth = 16;
  cfg.per_target_per_s = 2;
  cfg.limits = Limits{128, 32, 56, 16, 96};
  MapperSettings s;
  s.pub_prefix = "hubPub";
  s.sub_prefix = "hubSub";
  s.switches = {true, true, true, true};
  s.local_code = "1234";
  return std::make_unique<Mapper>(cfg, s);
}

// Snapshot fixture, quiet time, then one live system message of the snapshot's hub.
void connect()
{
  g_m->table().begin_snapshot(0);
  for (const bewave_fixture::Message &m : bewave_fixture::load(bewave_fixture::kSnapshot))
  {
    g_m->on_message(m.topic, m.payload, m.retained, 0);
  }
  g_m->tick(kQuiet);
  g_m->on_message("hubPub/system/tx", "{\"mac\":\"001122334455\"}", false, kQuiet + 1);
}

} // namespace

// Fresh mapper and port before every test.
void setUp()
{
  g_m = make();
  gate_alarm_bridge::install(g_m.get());
}

// Removes the port, then the mapper.
void tearDown()
{
  gate_alarm_bridge::install(nullptr);
  g_m.reset();
}

// Snapshot + live system message: State 1, zone 1 is "Pełny" (DISARMED → 0), input 3 is 0, output 11 is 1.
void test_port_values_after_snapshot_and_live()
{
  connect();
  TEST_ASSERT_EQUAL(1, gao::port_state());
  TEST_ASSERT_EQUAL(0, gao::port_last_error());
  TEST_ASSERT_EQUAL_STRING("Pełny", g_m->table().zones()[0].name.c_str());
  TEST_ASSERT_EQUAL(1, g_m->table().zones()[0].nr);
  TEST_ASSERT_EQUAL(0, gao::port_zone_value(1));
  TEST_ASSERT_EQUAL(0, gao::port_input_value(3));
  TEST_ASSERT_EQUAL(1, gao::port_output_value(11));
  TEST_ASSERT_EQUAL(g_m->link().state_seq(), gao::port_state_seq());
  TEST_ASSERT_EQUAL(g_m->link().error_seq(), gao::port_error_seq());
}

// SwitchOn on output 11 with the local code: queued, published as hubSub/devices/11/rx {"on_off":1}.
void test_command_round_trip()
{
  connect();
  TEST_ASSERT_EQUAL(gao::CommandResult::Queued, gao::port_command(gao::Target::Output, 11, gao::Action::SwitchOn,
                                                                  "1234"));
  std::string topic;
  std::string payload;
  TEST_ASSERT_TRUE(g_m->publish_next(kQuiet + 2,
                                     [&](const Publish &p)
                                     {
                                       topic = p.topic;
                                       payload = p.payload;
                                       return PostResult::Accepted;
                                     }));
  TEST_ASSERT_EQUAL_STRING("hubSub/devices/11/rx", topic.c_str());
  TEST_ASSERT_EQUAL_STRING("{\"on_off\":1}", payload.c_str());
}

// A wrong code is refused through the port with LastError 1.
void test_command_wrong_code_refused()
{
  connect();
  TEST_ASSERT_EQUAL(gao::CommandResult::Refused, gao::port_command(gao::Target::Zone, 1, gao::Action::Arm, "9"));
  TEST_ASSERT_EQUAL(1, gao::port_last_error());
}

// Scene SwitchOff sends nothing and is no error: Queued for the object.
void test_scene_switch_off_is_queued_for_object()
{
  connect();
  TEST_ASSERT_EQUAL(gao::CommandResult::Queued, gao::port_command(gao::Target::Output, 201, gao::Action::SwitchOff,
                                                                  "1234"));
  TEST_ASSERT_EQUAL(0, gao::port_last_error());
}

// A null code counts as an empty code: refused (code mismatch).
void test_null_code_refused()
{
  connect();
  TEST_ASSERT_EQUAL(gao::CommandResult::Refused, gao::port_command(gao::Target::Zone, 1, gao::Action::Arm, nullptr));
}

// Without a mapper the objects read "no connection": State 0, LastError 2, values -1, commands refused.
void test_no_mapper_no_port()
{
  gate_alarm_bridge::install(nullptr);
  TEST_ASSERT_EQUAL(0, gao::port_state());
  TEST_ASSERT_EQUAL(gao::kNoPortError, gao::port_last_error());
  TEST_ASSERT_EQUAL(-1, gao::port_zone_value(1));
  TEST_ASSERT_EQUAL(gao::CommandResult::Refused, gao::port_command(gao::Target::Zone, 1, gao::Action::Arm, "1234"));
}

// Every result maps to the port answer.
void test_port_result_table()
{
  TEST_ASSERT_EQUAL(gao::CommandResult::Queued, gate_alarm_bridge::port_result(CommandResult::Accepted));
  TEST_ASSERT_EQUAL(gao::CommandResult::Queued, gate_alarm_bridge::port_result(CommandResult::Ignored));
  TEST_ASSERT_EQUAL(gao::CommandResult::Refused, gate_alarm_bridge::port_result(CommandResult::SwitchOff));
  TEST_ASSERT_EQUAL(gao::CommandResult::Refused, gate_alarm_bridge::port_result(CommandResult::NoLocalCode));
  TEST_ASSERT_EQUAL(gao::CommandResult::Refused, gate_alarm_bridge::port_result(CommandResult::CodeMismatch));
  TEST_ASSERT_EQUAL(gao::CommandResult::Refused, gate_alarm_bridge::port_result(CommandResult::Dropped));
  TEST_ASSERT_EQUAL(gao::CommandResult::Refused, gate_alarm_bridge::port_result(CommandResult::NoSource));
  TEST_ASSERT_EQUAL(gao::CommandResult::Refused, gate_alarm_bridge::port_result(CommandResult::QueueFull));
}

// Every port action maps to the same mapper action.
void test_action_table()
{
  TEST_ASSERT_EQUAL(Action::Arm, gate_alarm_bridge::mapper_action(gao::Action::Arm));
  TEST_ASSERT_EQUAL(Action::Disarm, gate_alarm_bridge::mapper_action(gao::Action::Disarm));
  TEST_ASSERT_EQUAL(Action::SwitchOn, gate_alarm_bridge::mapper_action(gao::Action::SwitchOn));
  TEST_ASSERT_EQUAL(Action::SwitchOff, gate_alarm_bridge::mapper_action(gao::Action::SwitchOff));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_port_values_after_snapshot_and_live);
  RUN_TEST(test_command_round_trip);
  RUN_TEST(test_command_wrong_code_refused);
  RUN_TEST(test_scene_switch_off_is_queued_for_object);
  RUN_TEST(test_null_code_refused);
  RUN_TEST(test_no_mapper_no_port);
  RUN_TEST(test_port_result_table);
  RUN_TEST(test_action_table);
  return UNITY_END();
}
