// Unit tests for bewave_map payload parsing (lib/clu/clu_bewave_map/src/bewave_parse.h) incl. the captured fixtures.
// Run: bash .claude/skills/openclu-coding/test.sh test_bewave_parse

#include "bewave_parse.h"
#include "../../support/bewave_fixture.h"

#include <unity.h>

#include <string>

using namespace bewave_map;

// Stateless functions: nothing to reset.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// A 19-digit sn is copied as text unchanged (a double would round it), quoted or not.
void test_parse_sn_raw_digits()
{
  Record r;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ParseResult::Ok),
                        static_cast<int>(parse(TopicKind::Profile, R"({"name":"P","sn":1000000000000013057})", r)));
  TEST_ASSERT_EQUAL_STRING("1000000000000013057", r.sn->c_str());
  parse(TopicKind::Scene, R"({"x":"\"sn\" text","sn" : "1000000000000013312"})", r);
  TEST_ASSERT_EQUAL_STRING("1000000000000013312", r.sn->c_str());
  parse(TopicKind::Scene, R"({"sn":"12x"})", r);
  TEST_ASSERT_FALSE(r.sn.has_value());
  parse(TopicKind::Scene, R"({"sn":-5})", r);
  TEST_ASSERT_FALSE(r.sn.has_value());
  TEST_ASSERT_FALSE(raw_sn(R"({"sn")").has_value());
}

// violation and on_off accept 0/1 and false/true; other values are Unknown.
void test_parse_violation_true_false()
{
  Record r;
  parse(TopicKind::Device, R"({"violation":true,"on_off":false})", r);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Bit::On), static_cast<int>(r.violation));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Bit::Off), static_cast<int>(r.on_off));
  parse(TopicKind::Device, R"({"violation":0,"on_off":1})", r);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Bit::Off), static_cast<int>(r.violation));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Bit::On), static_cast<int>(r.on_off));
  parse(TopicKind::Device, R"({"violation":2,"on_off":"1"})", r);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Bit::Unknown), static_cast<int>(r.violation));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Bit::Unknown), static_cast<int>(r.on_off));
}

// An absent field stays absent (not 0); profile fields are read only on profile topics.
void test_parse_absent_field_not_zero()
{
  Record r;
  parse(TopicKind::Device, R"({"name":"A","is_default":1})", r);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Bit::Absent), static_cast<int>(r.violation));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Bit::Absent), static_cast<int>(r.on_off));
  TEST_ASSERT_FALSE(r.battery.has_value());
  TEST_ASSERT_FALSE(r.sn.has_value());
  TEST_ASSERT_FALSE(r.is_default.has_value());
  parse(TopicKind::Profile, R"({"is_default":1,"entry_time":30,"exit_time":true,"temperature":"21.5"})", r);
  TEST_ASSERT_EQUAL_INT32(1, *r.is_default);
  TEST_ASSERT_EQUAL_INT32(30, *r.entry_time);
  TEST_ASSERT_EQUAL_INT32(1, *r.exit_time);
  TEST_ASSERT_EQUAL_FLOAT(21.5F, *r.temperature);
  TEST_ASSERT_FALSE(r.exit_time_counting.has_value());
}

// Empty payload is Empty; non-object and broken JSON are Malformed.
void test_parse_empty_payload()
{
  Record r;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ParseResult::Empty), static_cast<int>(parse(TopicKind::Device, "", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ParseResult::Malformed),
                        static_cast<int>(parse(TopicKind::Device, "[1]", r)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ParseResult::Malformed),
                        static_cast<int>(parse(TopicKind::Device, "{\"a\":", r)));
}

// The captured snapshot: 77 devices, 45 with input_state, 18 with on_off; profile fields as captured.
void test_parse_fixture_snapshot_counts()
{
  const auto msgs = bewave_fixture::load(bewave_fixture::kSnapshot);
  TEST_ASSERT_EQUAL_size_t(103, msgs.size());
  int devices = 0, input_state = 0, on_off = 0, profiles = 0, scenes = 0;
  for (const auto &m : msgs)
  {
    TopicRef ref;
    const TopicKind k = classify(m.topic, "hubPub", ref);
    Record r;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(ParseResult::Ok), static_cast<int>(parse(k, m.payload, r)));
    devices += k == TopicKind::Device;
    profiles += k == TopicKind::Profile;
    scenes += k == TopicKind::Scene;
    input_state += (k == TopicKind::Device && r.input_state) ? 1 : 0;
    on_off += (k == TopicKind::Device && r.on_off != Bit::Absent) ? 1 : 0;
    if (k == TopicKind::System)
    {
      TEST_ASSERT_EQUAL_STRING("001122334455", r.mac->c_str());
      TEST_ASSERT_EQUAL_STRING("hub", r.name->c_str());
    }
    if (k == TopicKind::Profile && *r.name == "Pełny")
    {
      TEST_ASSERT_EQUAL_STRING("1000000000000013056", r.sn->c_str());
      TEST_ASSERT_EQUAL_INT32(1, *r.is_default);
      TEST_ASSERT_EQUAL_STRING("DISARMED", r.arming_status->c_str());
    }
  }
  TEST_ASSERT_EQUAL_INT(77, devices);
  TEST_ASSERT_EQUAL_INT(45, input_state);
  TEST_ASSERT_EQUAL_INT(18, on_off);
  TEST_ASSERT_EQUAL_INT(2, profiles);
  TEST_ASSERT_EQUAL_INT(23, scenes);
}

// The largest captured payload (536 B) parses completely; every live message parses.
void test_parse_536_byte_payload()
{
  auto msgs = bewave_fixture::load(bewave_fixture::kSnapshot);
  const auto live = bewave_fixture::load(bewave_fixture::kLive);
  TEST_ASSERT_EQUAL_size_t(60, live.size());
  msgs.insert(msgs.end(), live.begin(), live.end());
  std::size_t largest = 0;
  for (const auto &m : msgs)
  {
    TopicRef ref;
    Record r;
    TEST_ASSERT_EQUAL_INT(static_cast<int>(ParseResult::Ok),
                          static_cast<int>(parse(classify(m.topic, "hubPub", ref), m.payload, r)));
    if (m.payload.size() > largest)
    {
      largest = m.payload.size();
      TEST_ASSERT_TRUE(r.name.has_value());
      TEST_ASSERT_TRUE(r.type.has_value());
    }
  }
  TEST_ASSERT_EQUAL_size_t(536, largest);
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_parse_sn_raw_digits);
  RUN_TEST(test_parse_violation_true_false);
  RUN_TEST(test_parse_absent_field_not_zero);
  RUN_TEST(test_parse_empty_payload);
  RUN_TEST(test_parse_fixture_snapshot_counts);
  RUN_TEST(test_parse_536_byte_payload);
  return UNITY_END();
}
