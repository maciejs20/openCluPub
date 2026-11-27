// Unit tests for the GATE ALARM web view (lib/clu/clu_bewave_map/src/bewave_view.h): exact JSON of an empty and of a
// filled table, null page fields, scenes switched off, problems, unsupported objects and a stopping sink.
// Run: bash .claude/skills/openclu-coding/test.sh test_bewave_view

#include "bewave_view.h"

#include <unity.h>

#include <memory>
#include <string>

using namespace bewave_map;

namespace
{

constexpr Limits kLimits{8, 4, 4, 2, 8};

// Mapper with prefixes "p"/`sub`, scenes switch `scenes`, a local code and the table limits `limits`.
std::unique_ptr<Mapper> mapper(bool scenes, const std::string &sub = "s", const Limits &limits = kLimits)
{
  MapperConfig cfg;
  cfg.live_timeout_ms = 100000;
  cfg.quiet_ms = 10;
  cfg.unconfirmed_ms = 100;
  cfg.queue_depth = 2;
  cfg.per_target_per_s = 2;
  cfg.limits = limits;
  MapperSettings s;
  s.pub_prefix = "p";
  s.sub_prefix = sub;
  s.switches = {true, false, true, scenes};
  s.local_code = "1";
  return std::make_unique<Mapper>(cfg, s);
}

// The whole view of `m` collected from the sink.
std::string view(const Mapper &m, const ViewExtras &x = {})
{
  std::string text;
  TEST_ASSERT_TRUE(view_json(m, x, [&text](const char *p, std::size_t n)
                             {
                               text.append(p, n);
                               return true;
                             }));
  return text;
}

// Feeds the fixture: hub with name and fw, a renamed profile (stale topic), a profile without sn, an input with
// page fields, an input without them, an output, a scene, a device above 256 and an output in the scene range.
void fill(Mapper &m)
{
  m.on_message("p/system/tx", "{\"mac\":\"AA\",\"name\":\"Hub\",\"fw_version\":\"1.2\"}", true, 0);
  m.on_message("p/alarms/Old/tx", "{\"name\":\"Old\",\"sn\":5,\"arming_status\":\"ARMED\",\"is_default\":1}", true, 0);
  m.on_message("p/alarms/Night zone/tx", "{\"name\":\"Night zone\",\"sn\":5,\"arming_status\":\"ARMED\"}", true, 0);
  m.on_message("p/alarms/Free/tx", "{\"name\":\"Free\",\"arming_status\":\"DISARMED\"}", true, 0);
  m.on_message("p/devices/3/tx",
               "{\"name\":\"Door\",\"type\":\"INT_E\",\"violation\":1,\"battery\":90,\"signal\":4,"
               "\"temperature\":21.5,\"alarm_detected\":0}",
               true, 0);
  m.on_message("p/devices/4/tx", "{\"name\":\"Hall\",\"type\":\"APD\",\"input_state\":\"x\"}", true, 0);
  m.on_message("p/devices/30/tx", "{\"name\":\"Light\",\"type\":\"ASW\",\"on_off\":1}", true, 0);
  m.on_message("p/devices/300/tx", "{\"name\":\"Far\",\"type\":\"APD\",\"violation\":0}", true, 0);
  m.on_message("p/devices/210/tx", "{\"name\":\"Plug\",\"type\":\"ASW\",\"on_off\":0}", true, 0);
  m.on_message("p/scenes/All off/tx", "{\"name\":\"All off\",\"sn\":7}", true, 0);
  m.on_message("p/system/tx", "{\"mac\":\"AA\"}", false, 4500);
}

} // namespace

// Resets nothing: every test builds its own mapper.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// An empty table: every list empty, hub and times null, controls from the settings.
void test_view_empty()
{
  const std::unique_ptr<Mapper> m = mapper(true);
  TEST_ASSERT_EQUAL_STRING(
      "{\"state\":0,\"last_error\":0,\"hub\":{\"name\":null,\"fw\":null,\"mac\":null,\"stored\":null,"
      "\"confirmed\":false,\"other\":false},\"live_at\":null,\"snapshot_at\":null,\"snapshot_complete\":false,"
      "\"scenes_on\":true,\"counters\":{\"messages\":0,\"coalesced\":0,\"oversize\":0,\"unknown\":0,"
      "\"unknown_topics\":0,\"over_capacity\":0,\"sent\":0,\"refused\":0,\"dropped\":0,\"unconfirmed\":0},"
      "\"controls\":{\"arm\":true,\"disarm\":false,\"outputs\":true,\"scenes\":true,\"code_set\":true},"
      "\"zones\":[],\"scenes\":[],\"inputs\":[],\"outputs\":[],\"problems\":[],\"unsupported\":[]}",
      view(*m).c_str());
}

// The fixture table: exact text with stale topic, null page fields, unknown latch, problems and times in seconds.
void test_view_fixture()
{
  const std::unique_ptr<Mapper> m = mapper(true);
  fill(*m);
  m->tick(4520);
  ViewExtras x;
  x.oversize = 2;
  TEST_ASSERT_EQUAL_STRING(
      "{\"state\":1,\"last_error\":0,\"hub\":{\"name\":\"Hub\",\"fw\":\"1.2\",\"mac\":\"AA\",\"stored\":\"AA\","
      "\"confirmed\":true,\"other\":false},\"live_at\":4,\"snapshot_at\":null,\"snapshot_complete\":false,"
      "\"scenes_on\":true,\"counters\":{\"messages\":11,\"coalesced\":0,\"oversize\":2,\"unknown\":1,"
      "\"unknown_topics\":0,\"over_capacity\":0,\"sent\":0,\"refused\":0,\"dropped\":0,\"unconfirmed\":0},"
      "\"controls\":{\"arm\":true,\"disarm\":false,\"outputs\":true,\"scenes\":true,\"code_set\":true},"
      "\"zones\":[{\"nr\":1,\"name\":\"Night zo\",\"arming\":\"ARMED\",\"value\":1,\"unknown\":false,"
      "\"default\":true,\"missing\":false,\"stale\":[\"Old\"]},{\"nr\":2,\"name\":\"Free\",\"arming\":\"DISARMED\","
      "\"value\":0,\"unknown\":false,\"default\":null,\"missing\":false,\"stale\":[]}],"
      "\"scenes\":[{\"nr\":201,\"name\":\"All off\",\"missing\":false}],"
      "\"inputs\":[{\"nr\":3,\"name\":\"Door\",\"type\":\"INT_E\",\"src\":\"violation\",\"value\":1,"
      "\"unknown\":false,\"battery\":90,\"signal\":4,\"temperature\":21.5,\"alarm_detected\":0,\"missing\":false},"
      "{\"nr\":4,\"name\":\"Hall\",\"type\":\"APD\",\"src\":\"input_state\",\"value\":null,\"unknown\":true,"
      "\"battery\":null,\"signal\":null,\"temperature\":null,\"alarm_detected\":null,\"missing\":false}],"
      "\"outputs\":[{\"nr\":30,\"name\":\"Light\",\"type\":\"ASW\",\"value\":1,\"unknown\":false,"
      "\"missing\":false}],"
      "\"problems\":[{\"kind\":\"used_by_scenes\",\"of\":\"device\",\"nr\":210,\"name\":\"Plug\",\"missing\":false},"
      "{\"kind\":\"outside_range\",\"of\":\"device\",\"nr\":300,\"name\":\"Far\",\"missing\":false},"
      "{\"kind\":\"no_sn\",\"of\":\"zone\",\"nr\":2,\"name\":\"Free\",\"missing\":false}],"
      "\"unsupported\":[]}",
      view(*m, x).c_str());
}

// A completed snapshot gives snapshot_at in seconds of its completion.
void test_view_snapshot_time()
{
  const std::unique_ptr<Mapper> m = mapper(true);
  m->table().begin_snapshot(2000);
  m->tick(3999);
  TEST_ASSERT_TRUE(view(*m).find("\"snapshot_at\":3,\"snapshot_complete\":true") != std::string::npos);
}

// Scenes off: no "scenes" key, the scene-range output is an ordinary output, no scene problems.
void test_view_scenes_off()
{
  const std::unique_ptr<Mapper> m = mapper(false);
  fill(*m);
  const std::string v = view(*m);
  TEST_ASSERT_TRUE(v.find("\"scenes\":[") == std::string::npos);
  TEST_ASSERT_TRUE(v.find("{\"nr\":210,\"name\":\"Plug\",\"type\":\"ASW\",\"value\":0,") != std::string::npos);
  TEST_ASSERT_TRUE(v.find("used_by_scenes") == std::string::npos);
}

// A wildcard name is not publishable; a name whose command topic does not fit is too long; no free number.
void test_view_name_problems()
{
  const std::unique_ptr<Mapper> m = mapper(true, std::string(245, 's'));
  m->on_message("p/alarms/A+B/tx", "{\"name\":\"A+B\",\"sn\":1}", true, 0);
  m->on_message("p/alarms/Long/tx", "{\"name\":\"Long\",\"sn\":2}", true, 0);
  const std::string v = view(*m);
  const char *expected = "{\"kind\":\"not_publishable\",\"of\":\"zone\",\"nr\":1,\"name\":\"A+B\",\"missing\":false},"
                         "{\"kind\":\"name_too_long\",\"of\":\"zone\",\"nr\":2,\"name\":\"Long\",\"missing\":false}";
  TEST_ASSERT_TRUE(v.find(expected) != std::string::npos);
}

// Without <S> (gateway not configured) no name counts as too long: the problem is the missing prefix.
void test_view_no_prefix_no_name_problem()
{
  const std::unique_ptr<Mapper> m = mapper(true, "");
  m->on_message("p/alarms/Long/tx", "{\"name\":\"Long\",\"sn\":2}", true, 0);
  TEST_ASSERT_TRUE(view(*m).find("name_too_long") == std::string::npos);
}

// More profiles than zone numbers (32): the 33rd is listed as no_free_nr with nr null and left out of zones.
void test_view_no_free_nr()
{
  const std::unique_ptr<Mapper> m = mapper(true, "s", Limits{8, 40, 4, 2, 8});
  for (int i = 0; i < 33; ++i)
  {
    const std::string n = "Z" + std::to_string(i);
    m->on_message("p/alarms/" + n + "/tx", "{\"name\":\"" + n + "\",\"sn\":" + std::to_string(i + 1) + "}", true, 0);
  }
  const std::string v = view(*m);
  TEST_ASSERT_TRUE(v.find("{\"kind\":\"no_free_nr\",\"of\":\"zone\",\"nr\":null,\"name\":\"Z32\",") !=
                       std::string::npos);
  TEST_ASSERT_TRUE(v.find("\"Z32\",\"arming\"") ==
                   std::string::npos);
}

// The unsupported names are listed in order; null entries are skipped.
void test_view_unsupported()
{
  const std::unique_ptr<Mapper> m = mapper(true);
  const char *names[] = {"JAB1", nullptr, "JAB2"};
  ViewExtras x;
  x.unsupported = names;
  x.unsupported_count = 3;
  const std::string v = view(*m, x);
  TEST_ASSERT_TRUE(v.size() > 30);
  TEST_ASSERT_EQUAL_STRING(",\"unsupported\":[\"JAB1\",\"JAB2\"]}", v.substr(v.size() - 31).c_str());
}

// A sink that stops: view_json returns false and receives no further piece.
void test_view_sink_stops()
{
  const std::unique_ptr<Mapper> m = mapper(true);
  int calls = 0;
  TEST_ASSERT_FALSE(view_json(*m, {}, [&calls](const char *, std::size_t)
                              {
                                ++calls;
                                return false;
                              }));
  TEST_ASSERT_EQUAL(1, calls);
}

// Every problem kind has its fixed text.
void test_problem_texts()
{
  TEST_ASSERT_EQUAL_STRING("outside_range", problem_text(ProblemKind::OutsideRange));
  TEST_ASSERT_EQUAL_STRING("no_free_nr", problem_text(ProblemKind::NoFreeNr));
  TEST_ASSERT_EQUAL_STRING("used_by_scenes", problem_text(ProblemKind::UsedByScenes));
  TEST_ASSERT_EQUAL_STRING("name_too_long", problem_text(ProblemKind::NameTooLong));
  TEST_ASSERT_EQUAL_STRING("not_publishable", problem_text(ProblemKind::NotPublishable));
  TEST_ASSERT_EQUAL_STRING("no_sn", problem_text(ProblemKind::NoSn));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_view_empty);
  RUN_TEST(test_view_fixture);
  RUN_TEST(test_view_snapshot_time);
  RUN_TEST(test_view_scenes_off);
  RUN_TEST(test_view_name_problems);
  RUN_TEST(test_view_no_prefix_no_name_problem);
  RUN_TEST(test_view_no_free_nr);
  RUN_TEST(test_view_unsupported);
  RUN_TEST(test_view_sink_stops);
  RUN_TEST(test_problem_texts);
  return UNITY_END();
}
