// Unit tests for the bewave_map object to Nr table (lib/clu/clu_bewave_map/src/bewave_table.h).
// Run: bash .claude/skills/openclu-coding/test.sh test_bewave_table

#include "bewave_table.h"
#include "../../support/bewave_fixture.h"

#include <unity.h>

#include <memory>
#include <string>

using namespace bewave_map;

namespace
{

constexpr Limits kLimits{200, 40, 70, 4, 8};
constexpr std::uint32_t kQuiet = 50;

std::unique_ptr<Table> g_t;

// Feeds a full topic below "hubPub" with a JSON payload; returns on_message (or on_empty for "").
bool feed(const std::string &topic, const std::string &payload, bool retained = true, std::uint32_t now = 0)
{
  TopicRef ref;
  const std::string full = "hubPub/" + topic + "/tx";
  const TopicKind k = classify(full, "hubPub", ref);
  Record r;
  if (parse(k, payload, r) == ParseResult::Empty)
  {
    return g_t->on_empty(k, ref);
  }
  return g_t->on_message(k, ref, r, retained, now);
}

// Profile payload with name, sn and arming status.
std::string prof(const std::string &name, const std::string &sn, const char *arming = "DISARMED")
{
  return "{\"name\":\"" + name + "\",\"sn\":" + sn + ",\"arming_status\":\"" + arming + "\"}";
}

// Profile message on alarms/<name>.
bool profile(const std::string &name, const std::string &sn, bool retained = true)
{
  return feed("alarms/" + name, prof(name, sn), retained);
}

// Scene message on scenes/<name>.
bool scene(const std::string &name, const std::string &sn, bool retained = true)
{
  return feed("scenes/" + name, "{\"name\":\"" + name + "\",\"sn\":" + sn + ",\"state\":\"IDLE\"}", retained);
}

// Finds a zone by Nr; nullptr when absent.
const Group *zone_nr(std::uint16_t nr)
{
  for (const Group &g : g_t->zones())
  {
    if (g.nr == nr)
    {
      return &g;
    }
  }
  return nullptr;
}

// Finds a device by id; nullptr when absent.
const Device *dev(std::uint16_t id)
{
  for (const Device &d : g_t->devices())
  {
    if (d.id == id)
    {
      return &d;
    }
  }
  return nullptr;
}

// Forget result as int for the asserts.
int fg(TopicKind k, std::uint16_t nr)
{
  return static_cast<int>(g_t->forget(k, nr));
}

} // namespace

// Fresh table before each test.
void setUp()
{
  g_t = std::make_unique<Table>(kLimits, kQuiet, true);
}

// Releases the table.
void tearDown()
{
  g_t.reset();
}

// The captured snapshot fills 77 devices, 2 zones (Nr 1, 2 in arrival order), 23 scenes and the hub MAC.
void test_fixture_snapshot_table()
{
  for (const auto &m : bewave_fixture::load(bewave_fixture::kSnapshot))
  {
    TopicRef ref;
    const TopicKind k = classify(m.topic, "hubPub", ref);
    Record r;
    parse(k, m.payload, r);
    g_t->on_message(k, ref, r, m.retained, 0);
  }
  TEST_ASSERT_EQUAL_size_t(77, g_t->devices().size());
  TEST_ASSERT_EQUAL_size_t(2, g_t->zones().size());
  TEST_ASSERT_EQUAL_size_t(23, g_t->scenes().size());
  TEST_ASSERT_EQUAL_STRING("001122334455", g_t->hub().c_str());
  TEST_ASSERT_EQUAL_STRING("Pełny", zone_nr(1)->name.c_str());
  TEST_ASSERT_EQUAL_STRING("Noc częściowy", zone_nr(2)->name.c_str());
  TEST_ASSERT_EQUAL_INT8(0, zone_nr(1)->value.value);
  TEST_ASSERT_EQUAL_INT32(1, *zone_nr(1)->is_default);
  const Device *rep = dev(41);
  TEST_ASSERT_EQUAL_STRING("ARU_200", rep->type.c_str());
  TEST_ASSERT_FALSE(Table::offered_input(*rep));
  TEST_ASSERT_FALSE(g_t->offered_output(*rep));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InSource::Violation), static_cast<int>(dev(1)->in));
}

// Device sources: violation wins, input_state otherwise; on_off makes an output.
void test_device_sources()
{
  TEST_ASSERT_TRUE(feed("devices/5", R"({"name":"A","type":"T","input_state":"NORMAL","on_off":1})"));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InSource::InputState), static_cast<int>(dev(5)->in));
  TEST_ASSERT_TRUE(dev(5)->out);
  TEST_ASSERT_EQUAL_INT8(0, dev(5)->input.value);
  TEST_ASSERT_EQUAL_INT8(1, dev(5)->output.value);
  TEST_ASSERT_TRUE(feed("devices/5", R"({"violation":1,"input_state":"NORMAL"})"));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InSource::Violation), static_cast<int>(dev(5)->in));
  TEST_ASSERT_FALSE(dev(5)->out);
  TEST_ASSERT_EQUAL_INT8(1, dev(5)->input.value);
}

// Id 256 is in range, 257 is listed outside the Satel range and offered as nothing.
void test_device_over_256_outside_range()
{
  feed("devices/256", R"({"violation":0,"on_off":0})");
  feed("devices/257", R"({"violation":0,"on_off":0})");
  g_t->set_scenes(false);
  TEST_ASSERT_FALSE(Table::outside_range(*dev(256)));
  TEST_ASSERT_TRUE(Table::offered_input(*dev(256)));
  TEST_ASSERT_TRUE(g_t->offered_output(*dev(256)));
  TEST_ASSERT_TRUE(Table::outside_range(*dev(257)));
  TEST_ASSERT_FALSE(Table::offered_input(*dev(257)));
  TEST_ASSERT_FALSE(g_t->offered_output(*dev(257)));
}

// With scenes on an output device 201 is not offered (200 is); with scenes off it is.
void test_scene_id_201_used_by_scenes()
{
  feed("devices/200", R"({"on_off":0})");
  feed("devices/201", R"({"on_off":0})");
  TEST_ASSERT_TRUE(g_t->offered_output(*dev(200)));
  TEST_ASSERT_TRUE(g_t->used_by_scenes(*dev(201)));
  TEST_ASSERT_FALSE(g_t->offered_output(*dev(201)));
  g_t->set_scenes(false);
  TEST_ASSERT_FALSE(g_t->scenes_on());
  TEST_ASSERT_TRUE(g_t->offered_output(*dev(201)));
}

// 32 profiles get Nr 1-32, the 33rd gets none.
void test_33rd_profile_no_free_number()
{
  for (int i = 0; i < 33; ++i)
  {
    TEST_ASSERT_TRUE(profile("P" + std::to_string(i), std::to_string(1000 + i)));
  }
  TEST_ASSERT_EQUAL_UINT16(32, g_t->zones()[31].nr);
  TEST_ASSERT_EQUAL_UINT16(0, g_t->zones()[32].nr);
}

// 56 scenes get Nr 201-256, the 57th gets none.
void test_57th_scene_no_free_number()
{
  for (int i = 0; i < 57; ++i)
  {
    scene("S" + std::to_string(i), std::to_string(2000 + i));
  }
  TEST_ASSERT_EQUAL_UINT16(201, g_t->scenes()[0].nr);
  TEST_ASSERT_EQUAL_UINT16(256, g_t->scenes()[55].nr);
  TEST_ASSERT_EQUAL_UINT16(0, g_t->scenes()[56].nr);
  TEST_ASSERT_EQUAL_INT8(0, g_t->scenes()[0].value.value);
}

// Entries beyond the injected capacity are refused and counted.
void test_capacity_refused_counted()
{
  g_t = std::make_unique<Table>(Limits{1, 1, 1, 0, 8}, kQuiet, true);
  TEST_ASSERT_TRUE(feed("devices/1", R"({"on_off":0})"));
  TEST_ASSERT_FALSE(feed("devices/2", R"({"on_off":0})"));
  TEST_ASSERT_TRUE(profile("A", "1"));
  TEST_ASSERT_FALSE(profile("B", "2"));
  TEST_ASSERT_TRUE(scene("C", "3"));
  TEST_ASSERT_FALSE(scene("D", "4"));
  TEST_ASSERT_EQUAL_UINT32(3, g_t->over_capacity());
  TEST_ASSERT_EQUAL_size_t(1, g_t->devices().size());
}

// A rename (new topic, same sn, live) keeps the Nr and makes the new name current; the old topic is stale.
void test_rename_keeps_nr()
{
  profile("Old", "77");
  TEST_ASSERT_TRUE(profile("New", "77", false));
  TEST_ASSERT_EQUAL_size_t(1, g_t->zones().size());
  TEST_ASSERT_EQUAL_UINT16(1, zone_nr(1)->nr);
  TEST_ASSERT_EQUAL_STRING("New", zone_nr(1)->name.c_str());
  TEST_ASSERT_EQUAL_size_t(2, zone_nr(1)->topics.size());
  TEST_ASSERT_EQUAL_STRING("Old", zone_nr(1)->topics[0].c_str());
}

// Before any live message, the retained topic received last is current.
void test_rename_both_retained_last_retained_current()
{
  profile("Old", "77");
  TEST_ASSERT_TRUE(profile("New", "77"));
  TEST_ASSERT_EQUAL_STRING("New", zone_nr(1)->name.c_str());
  TEST_ASSERT_TRUE(profile("Old", "77"));
  TEST_ASSERT_EQUAL_STRING("Old", zone_nr(1)->name.c_str());
}

// After a live message only another live message moves the current topic; state follows only the current one.
void test_live_message_picks_current_topic()
{
  profile("New", "77");
  profile("Old", "77", false);
  TEST_ASSERT_EQUAL_STRING("Old", zone_nr(1)->name.c_str());
  TEST_ASSERT_FALSE(feed("alarms/New", prof("New", "77", "ARMED")));
  TEST_ASSERT_EQUAL_STRING("Old", zone_nr(1)->name.c_str());
  TEST_ASSERT_EQUAL_INT8(0, zone_nr(1)->value.value);
  TEST_ASSERT_TRUE(feed("alarms/New", prof("New", "77", "ARMED"), false));
  TEST_ASSERT_EQUAL_STRING("New", zone_nr(1)->name.c_str());
  TEST_ASSERT_EQUAL_INT8(1, zone_nr(1)->value.value);
  TEST_ASSERT_EQUAL_STRING("ARMED", zone_nr(1)->arming_text.c_str());
}

// The stale topic list is bounded: the oldest non-current topic is dropped.
void test_stale_topics_bounded()
{
  g_t = std::make_unique<Table>(Limits{10, 10, 10, 1, 8}, kQuiet, true);
  profile("A", "9");
  profile("B", "9");
  profile("C", "9");
  TEST_ASSERT_EQUAL_size_t(2, g_t->zones()[0].topics.size());
  TEST_ASSERT_EQUAL_STRING("B", g_t->zones()[0].topics[0].c_str());
  TEST_ASSERT_EQUAL_STRING("C", g_t->zones()[0].name.c_str());
}

// A message without sn is keyed by its name and flagged; a later sn message on that topic moves the topic.
void test_message_without_sn()
{
  TEST_ASSERT_TRUE(feed("alarms/X", R"({"name":"X","arming_status":"DISARMED"})"));
  TEST_ASSERT_TRUE(zone_nr(1)->no_sn);
  TEST_ASSERT_EQUAL_STRING("X", zone_nr(1)->key.c_str());
  TEST_ASSERT_TRUE(profile("X", "55"));
  TEST_ASSERT_TRUE(zone_nr(1)->missing);
  TEST_ASSERT_FALSE(zone_nr(2)->no_sn);
  TEST_ASSERT_EQUAL_STRING("55", zone_nr(2)->key.c_str());
}

// Snapshot completion: quiet-1 ms not complete, quiet ms complete, quiet+1 ms complete (fresh table each).
void test_snapshot_quiet_time_boundary()
{
  for (const std::uint32_t dt : {kQuiet - 1, kQuiet, kQuiet + 1})
  {
    setUp();
    g_t->begin_snapshot(1000);
    feed("devices/1", R"({"on_off":0})", true, 1010);
    TEST_ASSERT_EQUAL(dt >= kQuiet, g_t->poll(1010 + dt));
    TEST_ASSERT_EQUAL(dt >= kQuiet, g_t->snapshot_complete());
  }
  TEST_ASSERT_FALSE(g_t->poll(5000)); // only the completing call returns true
  Table idle(kLimits, kQuiet, true);
  TEST_ASSERT_FALSE(idle.poll(100000)); // no snapshot started
}

// After a complete snapshot an entry not seen is missing, its Nr kept; seen ones are not.
void test_missing_after_complete_snapshot()
{
  profile("A", "1");
  profile("B", "2");
  feed("devices/3", R"({"on_off":0})");
  feed("devices/4", R"({"on_off":0})");
  g_t->begin_snapshot(0);
  profile("B", "2");
  feed("devices/4", R"({"on_off":0})");
  TEST_ASSERT_TRUE(g_t->poll(kQuiet));
  TEST_ASSERT_TRUE(zone_nr(1)->missing);
  TEST_ASSERT_FALSE(zone_nr(2)->missing);
  TEST_ASSERT_TRUE(dev(3)->missing);
  TEST_ASSERT_FALSE(dev(4)->missing);
}

// A missing entry returns by itself when seen again, with the same Nr.
void test_missing_returns()
{
  profile("A", "1");
  feed("devices/3", R"({"on_off":0})");
  g_t->begin_snapshot(0);
  g_t->poll(kQuiet);
  TEST_ASSERT_FALSE(profile("A", "1", false));
  TEST_ASSERT_FALSE(feed("devices/3", R"({"on_off":0})", false));
  TEST_ASSERT_FALSE(zone_nr(1)->missing);
  TEST_ASSERT_FALSE(dev(3)->missing);
}

// An empty payload removes that topic; the object moves to its other topic, and is missing without topics.
void test_empty_payload_removes_topic()
{
  profile("Old", "1");
  profile("New", "1");
  TEST_ASSERT_TRUE(feed("alarms/New", ""));
  TEST_ASSERT_EQUAL_STRING("Old", zone_nr(1)->name.c_str());
  TEST_ASSERT_FALSE(zone_nr(1)->missing);
  TEST_ASSERT_FALSE(feed("alarms/Old", ""));
  TEST_ASSERT_TRUE(zone_nr(1)->missing);
  feed("devices/3", R"({"on_off":0})");
  TEST_ASSERT_FALSE(feed("devices/3", ""));
  TEST_ASSERT_TRUE(dev(3)->missing);
  TEST_ASSERT_FALSE(feed("system", ""));
}

// Forget is refused for an entry that is not missing and for unknown numbers or kinds.
void test_forget_only_missing()
{
  profile("A", "1");
  feed("devices/3", R"({"on_off":0})");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ForgetResult::NotMissing), fg(TopicKind::Profile, 1));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ForgetResult::NotMissing), fg(TopicKind::Device, 3));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ForgetResult::NotFound), fg(TopicKind::Profile, 9));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ForgetResult::NotFound), fg(TopicKind::Device, 9));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ForgetResult::NotFound), fg(TopicKind::System, 1));
  feed("devices/3", "");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ForgetResult::Ok), fg(TopicKind::Device, 3));
  TEST_ASSERT_EQUAL_size_t(0, g_t->devices().size());
}

// Forgetting a missing zone frees its Nr, which the next new profile takes (lowest free).
void test_forget_frees_lowest_nr()
{
  profile("A", "1");
  profile("B", "2");
  feed("alarms/A", "");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ForgetResult::Ok), fg(TopicKind::Profile, 1));
  profile("C", "3");
  TEST_ASSERT_EQUAL_STRING("C", zone_nr(1)->name.c_str());
  scene("S", "5");
  feed("scenes/S", "");
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ForgetResult::Ok), fg(TopicKind::Scene, 201));
  TEST_ASSERT_EQUAL_size_t(0, g_t->scenes().size());
}

// State changes (arming, violation, on_off) are not store changes; name and type changes are.
void test_state_change_not_store_change()
{
  profile("A", "1");
  TEST_ASSERT_FALSE(feed("alarms/A", prof("A", "1", "ARMED"), false));
  TEST_ASSERT_FALSE(feed("alarms/A", prof("A", "1", "EXIT_TIME"), false));
  TEST_ASSERT_EQUAL_INT8(1, zone_nr(1)->value.value);
  TEST_ASSERT_EQUAL_UINT32(1, g_t->unknown_count());
  feed("devices/3", R"({"name":"D","type":"T","violation":0,"on_off":0})");
  TEST_ASSERT_FALSE(feed("devices/3", R"({"name":"D","type":"T","violation":1,"on_off":1})", false));
  TEST_ASSERT_FALSE(feed("devices/3", R"({"violation":5,"on_off":7})", false));
  TEST_ASSERT_EQUAL_UINT32(3, g_t->unknown_count());
  TEST_ASSERT_TRUE(feed("devices/3", R"({"name":"D2","violation":1,"on_off":1})", false));
  TEST_ASSERT_TRUE(feed("devices/3", R"({"type":"T2","violation":1,"on_off":1})", false));
  TEST_ASSERT_TRUE(feed("system", R"({"mac":"AABBCCDDEEFF"})"));
  TEST_ASSERT_FALSE(feed("system", R"({"mac":"AABBCCDDEEFF"})"));
  TEST_ASSERT_FALSE(feed("other", R"({"mac":"x"})"));
}

// The display copy is cut at a UTF-8 boundary: "Pełny" (P e ł=2 bytes n y) cut at 3 bytes gives "Pe".
void test_name_cut_at_utf8_boundary()
{
  TEST_ASSERT_EQUAL_STRING("Pe", std::string(utf8_cut("Pełny", 3)).c_str());
  TEST_ASSERT_EQUAL_STRING("Peł", std::string(utf8_cut("Pełny", 4)).c_str());
  TEST_ASSERT_EQUAL_STRING("Pełny", std::string(utf8_cut("Pełny", 6)).c_str());
  TEST_ASSERT_EQUAL_STRING("Noc czę", std::string(g_t->display_name("Noc częściowy")).c_str());
  profile("Noc częściowy", "1");
  TEST_ASSERT_EQUAL_STRING("Noc częściowy", zone_nr(1)->name.c_str());
}

// clear() empties everything.
void test_clear_empties()
{
  profile("A", "1");
  feed("system", R"({"mac":"AA"})");
  g_t->clear();
  TEST_ASSERT_EQUAL_size_t(0, g_t->zones().size());
  TEST_ASSERT_EQUAL_STRING("", g_t->hub().c_str());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_fixture_snapshot_table);
  RUN_TEST(test_device_sources);
  RUN_TEST(test_device_over_256_outside_range);
  RUN_TEST(test_scene_id_201_used_by_scenes);
  RUN_TEST(test_33rd_profile_no_free_number);
  RUN_TEST(test_57th_scene_no_free_number);
  RUN_TEST(test_capacity_refused_counted);
  RUN_TEST(test_rename_keeps_nr);
  RUN_TEST(test_rename_both_retained_last_retained_current);
  RUN_TEST(test_live_message_picks_current_topic);
  RUN_TEST(test_stale_topics_bounded);
  RUN_TEST(test_message_without_sn);
  RUN_TEST(test_snapshot_quiet_time_boundary);
  RUN_TEST(test_missing_after_complete_snapshot);
  RUN_TEST(test_missing_returns);
  RUN_TEST(test_empty_payload_removes_topic);
  RUN_TEST(test_forget_only_missing);
  RUN_TEST(test_forget_frees_lowest_nr);
  RUN_TEST(test_state_change_not_store_change);
  RUN_TEST(test_name_cut_at_utf8_boundary);
  RUN_TEST(test_clear_empties);
  return UNITY_END();
}
