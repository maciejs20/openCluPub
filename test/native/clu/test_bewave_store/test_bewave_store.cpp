// Unit tests for the bewave_map persisted mapping format v1 (lib/clu/clu_bewave_map/src/bewave_store.h).
// Run: bash .claude/skills/openclu-coding/test.sh test_bewave_store

#include "bewave_store.h"
#include "../../support/bewave_fixture.h"

#include <unity.h>

#include <string>
#include <vector>

using namespace bewave_map;

namespace
{

constexpr Limits kLimits{200, 40, 70, 4, 16};

// The example of alarm.md 3.3, written compactly in the key order write_json uses.
constexpr const char *kSpecExample =
    R"({"v":1,"hub":"00:11:22:33:44:55",)"
    R"("zones":[{"nr":1,"sn":"1000000000000000000","name":"Night"},{"nr":2,"sn":"1000000000000000256","name":"Full"}],)"
    R"("scenes":[{"nr":201,"sn":"1000000000000000512","name":"All off"}],)"
    R"("devices":[{"id":12,"name":"Hall detector","type":"APD_200","in":"violation","out":false},)"
    R"({"id":30,"name":"Garden light","type":"ASW_220","in":"input_state","out":true}]})";

// Serialises a table into a string (empty on failure).
std::string dump(const Table &t)
{
  std::vector<char> buf(65536);
  std::size_t len = 0;
  return write_json(t, buf.data(), buf.size(), len) ? std::string(buf.data(), len) : std::string();
}

// Loads `text` into a fresh table and returns the result.
LoadResult load_text(const std::string &text, Table &t)
{
  return load_json(text, t);
}

} // namespace

// Stateless functions: nothing to reset.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// Captured snapshot → write → fresh table → load → write gives the same text; no-sn and unnumbered handled.
void test_store_round_trip()
{
  Table t(kLimits, 50, true);
  for (const auto &m : bewave_fixture::load(bewave_fixture::kSnapshot))
  {
    TopicRef ref;
    const TopicKind k = classify(m.topic, "hubPub", ref);
    Record r;
    parse(k, m.payload, r);
    t.on_message(k, ref, r, m.retained, 0);
  }
  Record nosn;
  nosn.name = "Bez sn";
  TopicRef ref;
  ref.name = "Bez sn";
  t.on_message(TopicKind::Profile, ref, nosn, true, 0);
  const std::string first = dump(t);
  TEST_ASSERT_TRUE(first.find(R"({"nr":3,"sn":null,"name":"Bez sn"})") != std::string::npos);
  TEST_ASSERT_TRUE(first.find(R"({"nr":1,"sn":"1000000000000013056","name":"Pełny"})") != std::string::npos);
  Table fresh(kLimits, 50, true);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LoadResult::Ok), static_cast<int>(load_text(first, fresh)));
  TEST_ASSERT_EQUAL_STRING(first.c_str(), dump(fresh).c_str());
  TEST_ASSERT_EQUAL_size_t(77, fresh.devices().size());
  TEST_ASSERT_TRUE(fresh.zones()[2].no_sn);
  TEST_ASSERT_EQUAL_STRING("Bez sn", fresh.zones()[2].key.c_str());
}

// The spec example loads and is written back byte for byte.
void test_store_example_from_spec()
{
  Table t(kLimits, 50, true);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LoadResult::Ok), static_cast<int>(load_text(kSpecExample, t)));
  TEST_ASSERT_EQUAL_STRING("00:11:22:33:44:55", t.hub().c_str());
  TEST_ASSERT_EQUAL_UINT16(201, t.scenes()[0].nr);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InSource::InputState), static_cast<int>(t.devices()[1].in));
  TEST_ASSERT_EQUAL_STRING(kSpecExample, dump(t).c_str());
}

// An output buffer one byte too small is refused; exactly length + NUL fits.
void test_store_buffer_too_small()
{
  Table t(kLimits, 50, true);
  load_text(kSpecExample, t);
  const std::size_t need = std::string(kSpecExample).size() + 1;
  std::vector<char> buf(need);
  std::size_t len = 0;
  TEST_ASSERT_FALSE(write_json(t, buf.data(), need - 1, len));
  TEST_ASSERT_EQUAL_size_t(0, len);
  TEST_ASSERT_TRUE(write_json(t, buf.data(), need, len));
  TEST_ASSERT_EQUAL_size_t(need - 1, len);
  TEST_ASSERT_FALSE(write_json(t, nullptr, need, len));
}

// Every damage kind gives Damaged and leaves the table empty.
void test_store_damaged_cases()
{
  const std::string base = kSpecExample;
  // Each entry replaces the first occurrence of `from` in the example with `to`.
  const std::vector<std::pair<std::string, std::string>> cases = {
      {R"("v":1)", R"("v":2)"},                                     // unknown version
      {R"("v":1)", R"("v":"1")"},                                   // version wrong type
      {R"("hub":"00:11:22:33:44:55")", R"("hub":5)"},               // hub wrong type
      {R"("zones":[)", R"("zones":5,"x":[)"},                       // zones not an array
      {R"("nr":1,)", R"("nr":"1",)"},                               // nr wrong type
      {R"("nr":1,)", R"("nr":33,)"},                                // zone Nr out of range
      {R"("nr":1,)", R"("nr":0,)"},                                 // zone Nr below range
      {R"("nr":201)", R"("nr":200)"},                               // scene Nr out of range
      {R"("nr":1,)", R"("nr":2,)"},                                 // duplicate zone Nr
      {R"("1000000000000000256")", R"("1000000000000000000")"},     // duplicate sn
      {R"("1000000000000000000")", R"("10x")"},                     // sn not digits
      {R"("1000000000000000000")", R"(1000000000000000000)"},       // sn as number
      {R"("name":"Night")", R"("name":"")"},                        // empty name
      {R"("name":"Night")", R"("name":7)"},                         // name wrong type
      {R"("in":"violation")", R"("in":"other")"},                   // unknown input source
      {R"("in":"violation")", R"("in":1)"},                         // input source wrong type
      {R"("out":false)", R"("out":0)"},                             // out wrong type
      {R"("id":30)", R"("id":12)"},                                 // duplicate device id
      {R"("id":30)", R"("id":0)"},                                  // device id out of range
      {R"("type":"APD_200")", R"("type":null)"},                    // type missing
      {R"("devices":[)", R"("devices":[5,)"},                       // device not an object
      {R"("zones":[)", R"("zones":[5,)"},                           // zone not an object
      {R"({"v")", R"({"v)"},                                        // not JSON
  };
  for (const auto &[from, to] : cases)
  {
    std::string text = base;
    const std::size_t at = text.find(from);
    TEST_ASSERT_NOT_EQUAL(std::string::npos, at);
    text.replace(at, from.size(), to);
    Table t(kLimits, 50, true);
    load_text(kSpecExample, t);
    TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(LoadResult::Damaged), static_cast<int>(load_text(text, t)),
                                  to.c_str());
    TEST_ASSERT_EQUAL_size_t(0, t.devices().size() + t.zones().size() + t.scenes().size());
    TEST_ASSERT_EQUAL_STRING("", t.hub().c_str());
  }
}

// More stored entries than the injected capacity is Damaged.
void test_store_over_capacity_damaged()
{
  Table small(Limits{1, 1, 1, 0, 8}, 50, true);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LoadResult::Damaged), static_cast<int>(load_text(kSpecExample, small)));
  Table no_scenes(Limits{2, 2, 0, 0, 8}, 50, true);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LoadResult::Damaged), static_cast<int>(load_text(kSpecExample, no_scenes)));
  Table one_dev(Limits{1, 2, 1, 0, 8}, 50, true);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(LoadResult::Damaged), static_cast<int>(load_text(kSpecExample, one_dev)));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_store_round_trip);
  RUN_TEST(test_store_example_from_spec);
  RUN_TEST(test_store_buffer_too_small);
  RUN_TEST(test_store_damaged_cases);
  RUN_TEST(test_store_over_capacity_damaged);
  return UNITY_END();
}
