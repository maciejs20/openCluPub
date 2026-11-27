// Unit tests for the GATE ALARM mapper (lib/clu/clu_bewave_map/src/bewave_mapper.h) on the captured hub fixtures.
// Run: bash .claude/skills/openclu-coding/test.sh test_bewave_mapper

#include "bewave_mapper.h"
#include "../../support/bewave_fixture.h"

#include <unity.h>

#include <memory>
#include <string>
#include <vector>

using namespace bewave_map;

namespace
{

constexpr std::uint32_t kTimeout = 93000;
constexpr std::uint32_t kQuiet = 50;
constexpr std::uint32_t kUnconfirmed = 5000;
constexpr const char *kHub = "001122334455";

std::unique_ptr<Mapper> g_m;

// Mapper with every switch on, scenes on and local code "1234"; `topic_cap` and `sub` set the transport topic limit
// and <S>.
std::unique_ptr<Mapper> make(std::size_t topic_cap = 0, const std::string &sub = "hubSub")
{
  MapperConfig cfg;
  cfg.live_timeout_ms = kTimeout;
  cfg.quiet_ms = kQuiet;
  cfg.unconfirmed_ms = kUnconfirmed;
  cfg.queue_depth = 16;
  cfg.per_target_per_s = 2;
  cfg.limits = Limits{200, 40, 70, 4, 96};
  cfg.topic_cap = topic_cap;
  MapperSettings s;
  s.pub_prefix = "hubPub";
  s.sub_prefix = sub;
  s.switches = {true, true, true, true};
  s.local_code = "1234";
  return std::make_unique<Mapper>(cfg, s);
}

// Feeds every message of a fixture file at time `now`.
void replay(const char *path, std::uint32_t now)
{
  for (const bewave_fixture::Message &m : bewave_fixture::load(path))
  {
    g_m->on_message(m.topic, m.payload, m.retained, now);
  }
}

// Live system message of `mac`.
void live_system(std::uint32_t now, const char *mac = kHub)
{
  g_m->on_message("hubPub/system/tx", std::string("{\"mac\":\"") + mac + "\"}", false, now);
}

// Snapshot, quiet time, first live system message: State 1.
void connect()
{
  replay(bewave_fixture::kSnapshot, 0);
  g_m->tick(kQuiet);
  live_system(kQuiet + 1);
}

// Every value of zones 1-32 and Nr 1-256 as inputs and outputs.
std::vector<int> all_values()
{
  std::vector<int> v;
  for (std::uint16_t nr = 1; nr <= kZoneNrLast; ++nr)
  {
    v.push_back(g_m->zone_value(nr));
  }
  for (std::uint16_t nr = 1; nr <= kMaxSatelDevice; ++nr)
  {
    v.push_back(g_m->input_value(nr));
    v.push_back(g_m->output_value(nr));
  }
  return v;
}

// Profile message for `name` with sn and arming status.
void profile(const char *name, const char *sn, const char *arming, std::uint32_t now)
{
  g_m->on_message(std::string("hubPub/alarms/") + name + "/tx",
                  std::string("{\"name\":\"") + name + "\",\"sn\":" + sn + ",\"arming_status\":\"" + arming + "\"}",
                  false, now);
}

// The next command of `m` into `out` (publish_next with a post that always succeeds).
bool next_publish(Mapper &m, std::uint32_t now_ms, Publish &out)
{
  return m.publish_next(now_ms,
                        [&out](const Publish &p)
                        {
                          out = p;
                          return PostResult::Accepted;
                        });
}

} // namespace

// Fresh mapper before every test.
void setUp()
{
  g_m = make();
}

// Releases the mapper.
void tearDown()
{
  g_m.reset();
}

// Snapshot alone: values -1 and State 0 until the first live system message.
void test_minus_1_before_live()
{
  replay(bewave_fixture::kSnapshot, 0);
  g_m->tick(kQuiet);
  TEST_ASSERT_EQUAL(0, g_m->link().state());
  TEST_ASSERT_EQUAL(-1, g_m->zone_value(1));
  TEST_ASSERT_EQUAL(-1, g_m->input_value(1));
  TEST_ASSERT_EQUAL(-1, g_m->output_value(11));
  live_system(kQuiet + 1);
  TEST_ASSERT_EQUAL(1, g_m->link().state());
  TEST_ASSERT_EQUAL(0, g_m->zone_value(1));
  TEST_ASSERT_EQUAL(1, g_m->input_value(1));
  TEST_ASSERT_EQUAL(1, g_m->output_value(11));
}

// The first hub of the snapshot is stored (store changed) and the table follows it.
void test_first_hub_stored_in_table()
{
  TEST_ASSERT_TRUE(g_m->on_message("hubPub/system/tx", std::string("{\"mac\":\"") + kHub + "\"}", true, 0));
  TEST_ASSERT_EQUAL_STRING(kHub, g_m->table().hub().c_str());
}

// Live fixture after the snapshot: device noise changes no value; only the two real violation changes of the
// capture (device 34 at line 36, device 37 at line 59) change one value each.
void test_live_noise_no_value_change()
{
  connect();
  std::vector<int> prev = all_values();
  std::vector<int> changed_lines;
  int line = 0;
  for (const bewave_fixture::Message &m : bewave_fixture::load(bewave_fixture::kLive))
  {
    ++line;
    g_m->on_message(m.topic, m.payload, m.retained, kQuiet + 2);
    std::vector<int> now = all_values();
    if (now != prev)
    {
      changed_lines.push_back(line);
    }
    prev = std::move(now);
  }
  TEST_ASSERT_EQUAL(2, changed_lines.size());
  TEST_ASSERT_EQUAL(36, changed_lines[0]);
  TEST_ASSERT_EQUAL(59, changed_lines[1]);
  TEST_ASSERT_EQUAL(1, g_m->input_value(34));
  TEST_ASSERT_EQUAL(0, g_m->input_value(37));
}

// PARTIALLY_ARMED on both profiles reads 1.
void test_partially_armed_both_profiles()
{
  connect();
  profile("Pełny", "1000000000000013056", "PARTIALLY_ARMED", kQuiet + 2);
  profile("Noc częściowy", "1000000000000013312", "PARTIALLY_ARMED", kQuiet + 2);
  TEST_ASSERT_EQUAL(1, g_m->zone_value(1));
  TEST_ASSERT_EQUAL(1, g_m->zone_value(2));
}

// Scene outputs read 0 once connected; a zone without a source reads -1.
void test_scene_output_0_missing_minus_1()
{
  connect();
  TEST_ASSERT_EQUAL(0, g_m->output_value(201));
  TEST_ASSERT_EQUAL(-1, g_m->zone_value(32));
  TEST_ASSERT_EQUAL(-1, g_m->output_value(256));
}

// Another hub: State 0, no state taken from it; confirm resumes.
void test_other_hub_blocks_state()
{
  connect();
  live_system(kQuiet + 2, "AABBCCDDEEFF");
  TEST_ASSERT_EQUAL(-1, g_m->zone_value(1));
  profile("Pełny", "1000000000000013056", "ARMED", kQuiet + 3);
  TEST_ASSERT_EQUAL(ConfirmResult::NotSeen, g_m->confirm_hub(kHub));
  TEST_ASSERT_EQUAL(ConfirmResult::Ok, g_m->confirm_hub("AABBCCDDEEFF"));
  TEST_ASSERT_EQUAL_STRING("AABBCCDDEEFF", g_m->table().hub().c_str());
  live_system(kQuiet + 4, "AABBCCDDEEFF");
  TEST_ASSERT_EQUAL(0, g_m->zone_value(1));
}

// Accepted arm leaves with the exact topic and payload and clears LastError 1.
void test_command_published()
{
  connect();
  TEST_ASSERT_EQUAL(CommandResult::CodeMismatch, g_m->command(Action::Arm, 2, "1", "1111"));
  TEST_ASSERT_EQUAL(LinkError::Code, g_m->link().last_error());
  TEST_ASSERT_EQUAL(CommandResult::Accepted, g_m->command(Action::Arm, 2, "_", "1234"));
  TEST_ASSERT_EQUAL(LinkError::None, g_m->link().last_error());
  Publish p;
  TEST_ASSERT_TRUE(next_publish(*g_m, kQuiet + 2, p));
  TEST_ASSERT_EQUAL_STRING("hubSub/alarms/Noc częściowy/rx", p.topic);
  TEST_ASSERT_EQUAL_STRING("{\"action\":\"ARM\"}", p.payload);
  TEST_ASSERT_EQUAL(1, g_m->queue().counters().sent);
  TEST_ASSERT_FALSE(next_publish(*g_m, kQuiet + 2, p));
}

// Device output and scene topics; scene SwitchOff sends nothing.
void test_output_and_scene_commands()
{
  connect();
  TEST_ASSERT_EQUAL(CommandResult::Accepted, g_m->command(Action::SwitchOff, 11, "1234", ""));
  TEST_ASSERT_EQUAL(CommandResult::Accepted, g_m->command(Action::SwitchOn, 201, "1234", ""));
  TEST_ASSERT_EQUAL(CommandResult::Ignored, g_m->command(Action::SwitchOff, 201, "1234", ""));
  Publish p;
  TEST_ASSERT_TRUE(next_publish(*g_m, kQuiet + 2, p));
  TEST_ASSERT_EQUAL_STRING("hubSub/devices/11/rx", p.topic);
  TEST_ASSERT_EQUAL_STRING("{\"on_off\":0}", p.payload);
  TEST_ASSERT_TRUE(next_publish(*g_m, kQuiet + 2, p));
  TEST_ASSERT_EQUAL_STRING("hubSub/scenes/Scena 01/rx", p.topic);
  TEST_ASSERT_EQUAL_STRING("{\"action\":\"START\"}", p.payload);
  TEST_ASSERT_FALSE(next_publish(*g_m, kQuiet + 2, p));
}

// State 0: dropped, LastError 4, counter; the next sent command clears 4.
void test_dropped_then_sent_clears_4()
{
  replay(bewave_fixture::kSnapshot, 0);
  TEST_ASSERT_EQUAL(CommandResult::Dropped, g_m->command(Action::Arm, 1, "1234", ""));
  TEST_ASSERT_EQUAL(LinkError::Dropped, g_m->link().last_error());
  TEST_ASSERT_EQUAL(1, g_m->queue().counters().dropped);
  live_system(1);
  g_m->command(Action::Arm, 1, "1234", "");
  TEST_ASSERT_EQUAL(LinkError::Dropped, g_m->link().last_error());
  Publish p;
  TEST_ASSERT_TRUE(next_publish(*g_m, 2, p));
  TEST_ASSERT_EQUAL(LinkError::None, g_m->link().last_error());
}

// Switch off: refused, LastError 5, counter.
void test_switch_off_refused()
{
  connect();
  MapperSettings s = g_m->settings();
  s.switches.arm = false;
  g_m->set_settings(s);
  TEST_ASSERT_EQUAL(CommandResult::SwitchOff, g_m->command(Action::Arm, 1, "1234", ""));
  TEST_ASSERT_EQUAL(LinkError::Refused, g_m->link().last_error());
  TEST_ASSERT_EQUAL(1, g_m->queue().counters().refused);
}

// Missing target: LastError 6, cleared when that target's source returns, not by another one.
void test_no_source_cleared_when_source_returns()
{
  connect();
  TEST_ASSERT_EQUAL(CommandResult::NoSource, g_m->command(Action::Arm, 3, "1234", ""));
  TEST_ASSERT_EQUAL(LinkError::NoSource, g_m->link().last_error());
  profile("Pełny", "1000000000000013056", "DISARMED", kQuiet + 2);
  g_m->tick(kQuiet + 2);
  TEST_ASSERT_EQUAL(LinkError::NoSource, g_m->link().last_error());
  profile("Trzeci", "1000000000000099999", "DISARMED", kQuiet + 3);
  TEST_ASSERT_EQUAL(LinkError::None, g_m->link().last_error());
}

// A profile name with "+" cannot be addressed: NoSource.
void test_plus_in_name_no_source()
{
  connect();
  profile("A+B", "1000000000000099999", "DISARMED", kQuiet + 2);
  TEST_ASSERT_EQUAL(0, g_m->zone_value(3));
  TEST_ASSERT_EQUAL(CommandResult::NoSource, g_m->command(Action::Arm, 3, "1234", ""));
}

// A command whose target went away before release is not sent (LastError 6).
void test_source_gone_before_release()
{
  connect();
  g_m->command(Action::SwitchOn, 11, "1234", "");
  g_m->on_message("hubPub/devices/11/tx", "", true, kQuiet + 2);
  Publish p;
  TEST_ASSERT_FALSE(next_publish(*g_m, kQuiet + 2, p));
  TEST_ASSERT_EQUAL(LinkError::NoSource, g_m->link().last_error());
  TEST_ASSERT_EQUAL(0, g_m->queue().counters().sent);
}

// A command queued before the link dropped is dropped at release (LastError 4).
void test_link_down_before_release()
{
  connect();
  g_m->command(Action::SwitchOn, 11, "1234", "");
  g_m->tick(kQuiet + 1 + kTimeout);
  Publish p;
  TEST_ASSERT_FALSE(next_publish(*g_m, kQuiet + 2 + kTimeout, p));
  TEST_ASSERT_EQUAL(LinkError::Dropped, g_m->link().last_error());
  TEST_ASSERT_EQUAL(1, g_m->queue().counters().dropped);
}

// Unconfirmed counted by tick when the output does not reach the expected value.
void test_unconfirmed_via_tick()
{
  connect();
  g_m->command(Action::SwitchOff, 11, "1234", "");
  Publish p;
  next_publish(*g_m, 100, p);
  g_m->tick(100 + kUnconfirmed);
  TEST_ASSERT_EQUAL(1, g_m->queue().counters().unconfirmed);
}

// Unknown topics, invalid ids and malformed payloads are counted unknown; every message counted.
void test_unknown_counted()
{
  g_m->on_message("other/x", "{}", false, 0);
  g_m->on_message("hubPub/devices/0/tx", "{}", false, 0);
  g_m->on_message("hubPub/devices/5/tx", "nope", false, 0);
  g_m->on_message("hubPub/system/tx", "nope", false, 0);
  TEST_ASSERT_EQUAL(4, g_m->counters().unknown);
  TEST_ASSERT_EQUAL(4, g_m->counters().messages);
}

// load() takes the stored hub: another MAC is then another hub.
void test_load_sets_hub()
{
  TEST_ASSERT_EQUAL(LoadResult::Ok,
                    g_m->load("{\"v\":1,\"hub\":\"001122334455\",\"zones\":[],\"scenes\":[],\"devices\":[]}"));
  live_system(0, "AABBCCDDEEFF");
  TEST_ASSERT_TRUE(g_m->link().other_hub());
}

// I2: a profile name of 159 bytes under a 64-character <S> makes a 234-byte topic, above the gateway limit (172 + NUL):
// the command is refused at check time as a target without source (LastError 6), nothing is queued.
void test_long_name_refused_at_check()
{
  g_m = make(173, std::string(64, 'S'));
  connect();
  const std::string name(159, 'n');
  g_m->on_message("hubPub/alarms/" + name + "/tx", "{\"name\":\"" + name + "\",\"sn\":987654321}", false,
                  kQuiet + 2);
  std::uint16_t nr = 0;
  for (const Group &z : g_m->table().zones())
  {
    nr = z.name == name ? z.nr : nr;
  }
  TEST_ASSERT_NOT_EQUAL(0, nr);
  TEST_ASSERT_EQUAL(CommandResult::NoSource, g_m->command(Action::Arm, nr, "1234", ""));
  TEST_ASSERT_EQUAL(LinkError::NoSource, g_m->link().last_error());
  TEST_ASSERT_EQUAL(0, g_m->queue().size());
}

// I2: a post the transport refuses for good drops the command as LastError 6 instead of blocking the queue; the next
// command still leaves.
void test_refused_for_good_post_not_requeued()
{
  connect();
  TEST_ASSERT_EQUAL(CommandResult::Accepted, g_m->command(Action::SwitchOn, 11, "1234", ""));
  TEST_ASSERT_FALSE(g_m->publish_next(kQuiet + 2, [](const Publish &) { return PostResult::Refused; }));
  TEST_ASSERT_EQUAL(0, g_m->queue().size());
  TEST_ASSERT_EQUAL(1, g_m->queue().counters().refused);
  TEST_ASSERT_EQUAL(LinkError::NoSource, g_m->link().last_error());
  TEST_ASSERT_EQUAL(CommandResult::Accepted, g_m->command(Action::SwitchOff, 11, "1234", ""));
  Publish p;
  TEST_ASSERT_TRUE(next_publish(*g_m, kQuiet + 2, p));
  TEST_ASSERT_EQUAL_STRING("hubSub/devices/11/rx", p.topic);
}

// A refused post keeps the command queued: not sent, no LastError change; the next accepted post sends it.
void test_refused_post_keeps_command()
{
  connect();
  TEST_ASSERT_EQUAL(CommandResult::Accepted, g_m->command(Action::SwitchOn, 11, "1234", ""));
  int calls = 0;
  TEST_ASSERT_FALSE(g_m->publish_next(kQuiet + 2,
                                      [&](const Publish &p)
                                      {
                                        ++calls;
                                        TEST_ASSERT_EQUAL_STRING("hubSub/devices/11/rx", p.topic);
                                        return PostResult::Retry;
                                      }));
  TEST_ASSERT_EQUAL(1, calls);
  TEST_ASSERT_EQUAL(1, g_m->queue().size());
  TEST_ASSERT_EQUAL(0, g_m->queue().counters().sent);
  TEST_ASSERT_EQUAL(LinkError::None, g_m->link().last_error());
  Publish p;
  TEST_ASSERT_TRUE(next_publish(*g_m, kQuiet + 3, p));
  TEST_ASSERT_EQUAL_STRING("{\"on_off\":1}", p.payload);
  TEST_ASSERT_EQUAL(1, g_m->queue().counters().sent);
}

// Runs the mapper tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_minus_1_before_live);
  RUN_TEST(test_first_hub_stored_in_table);
  RUN_TEST(test_live_noise_no_value_change);
  RUN_TEST(test_partially_armed_both_profiles);
  RUN_TEST(test_scene_output_0_missing_minus_1);
  RUN_TEST(test_other_hub_blocks_state);
  RUN_TEST(test_command_published);
  RUN_TEST(test_output_and_scene_commands);
  RUN_TEST(test_dropped_then_sent_clears_4);
  RUN_TEST(test_switch_off_refused);
  RUN_TEST(test_no_source_cleared_when_source_returns);
  RUN_TEST(test_plus_in_name_no_source);
  RUN_TEST(test_source_gone_before_release);
  RUN_TEST(test_link_down_before_release);
  RUN_TEST(test_unconfirmed_via_tick);
  RUN_TEST(test_unknown_counted);
  RUN_TEST(test_load_sets_hub);
  RUN_TEST(test_refused_post_keeps_command);
  RUN_TEST(test_long_name_refused_at_check);
  RUN_TEST(test_refused_for_good_post_not_requeued);
  return UNITY_END();
}
