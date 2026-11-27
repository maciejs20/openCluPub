// Unit tests for the latest-state MQTT receive slots (lib/plugins/plugins_mqtt_slots/src/mqtt_slots.h).
// Run: bash .claude/skills/openclu-coding/test.sh test_mqtt_slots

#include "mqtt_slots.h"

#include <unity.h>

#include <memory>
#include <string>

using namespace mqtt_slots;

namespace
{

constexpr std::size_t kPayloadMax = 1024;
constexpr std::size_t kTopicMax = 172;

std::unique_ptr<SlotStore> g_s;

// Blocks handed out and released by the counting allocator, and the allocation that fails (0 = none).
int g_allocs = 0;
int g_frees = 0;
int g_fail_at = 0;

// Counting allocator of the tests: fails the g_fail_at-th allocation.
void *count_alloc(std::size_t bytes)
{
  ++g_allocs;
  return g_allocs == g_fail_at ? nullptr : ::operator new(bytes);
}

// Counting release of the tests.
void count_release(void *block)
{
  ++g_frees;
  ::operator delete(block);
}

// Puts a text payload, not fragmented.
PutResult put(const std::string &topic, const std::string &payload, bool retained = false)
{
  return g_s->put(topic, payload.data(), payload.size(), retained, false);
}

} // namespace

// Fresh store (capacity 3) and allocator counters before every test.
void setUp()
{
  g_allocs = 0;
  g_frees = 0;
  g_fail_at = 0;
  g_s = std::make_unique<SlotStore>(3, kPayloadMax, kTopicMax);
}

// Releases the store.
void tearDown()
{
  g_s.reset();
}

// Same topic unread: overwritten, Coalesced, counted; take returns the newest payload once.
void test_overwrite_coalesced()
{
  TEST_ASSERT_EQUAL(PutResult::Stored, put("a", "1", true));
  TEST_ASSERT_EQUAL(PutResult::Coalesced, put("a", "22", false));
  TEST_ASSERT_EQUAL(1, g_s->counters().coalesced);
  TEST_ASSERT_EQUAL(1, g_s->slots());
  SlotCopy c;
  TEST_ASSERT_TRUE(g_s->take(c));
  TEST_ASSERT_EQUAL_STRING("a", c.topic.c_str());
  TEST_ASSERT_EQUAL_STRING("22", c.payload.c_str());
  TEST_ASSERT_FALSE(c.retained);
  TEST_ASSERT_FALSE(g_s->take(c));
}

// Same topic already read: Stored, not coalesced.
void test_overwrite_after_read_stored()
{
  put("a", "1");
  SlotCopy c;
  g_s->take(c);
  TEST_ASSERT_EQUAL(PutResult::Stored, put("a", "2"));
  TEST_ASSERT_EQUAL(0, g_s->counters().coalesced);
}

// Payload 1024 stored, 1025 Oversize and nothing stored.
void test_oversize_payload_boundary()
{
  TEST_ASSERT_EQUAL(PutResult::Stored, put("a", std::string(kPayloadMax, 'x')));
  TEST_ASSERT_EQUAL(PutResult::Oversize, put("b", std::string(kPayloadMax + 1, 'x')));
  TEST_ASSERT_EQUAL(1, g_s->counters().oversize);
  TEST_ASSERT_EQUAL(1, g_s->slots());
  SlotCopy c;
  TEST_ASSERT_TRUE(g_s->take(c));
  TEST_ASSERT_EQUAL(kPayloadMax, c.payload.size());
}

// Oversize on an existing topic keeps the stored copy.
void test_oversize_keeps_existing()
{
  put("a", "keep");
  put("a", std::string(kPayloadMax + 1, 'x'));
  SlotCopy c;
  g_s->take(c);
  TEST_ASSERT_EQUAL_STRING("keep", c.payload.c_str());
}

// Topic 172 stored, 173 Oversize.
void test_topic_boundary()
{
  TEST_ASSERT_EQUAL(PutResult::Stored, put(std::string(kTopicMax, 't'), "1"));
  TEST_ASSERT_EQUAL(PutResult::Oversize, put(std::string(kTopicMax + 1, 't'), "1"));
}

// Fragmented: Oversize, nothing stored.
void test_fragmented()
{
  TEST_ASSERT_EQUAL(PutResult::Oversize, g_s->put("a", "1", 1, false, true));
  TEST_ASSERT_EQUAL(0, g_s->slots());
}

// New topic with no free slot: Full; known topics still update.
void test_full()
{
  put("a", "1");
  put("b", "1");
  put("c", "1");
  TEST_ASSERT_EQUAL(PutResult::Full, put("d", "1"));
  TEST_ASSERT_EQUAL(1, g_s->counters().full);
  TEST_ASSERT_EQUAL(PutResult::Coalesced, put("a", "2"));
}

// Empty payload is stored (removal for the mapper).
void test_empty_payload_stored()
{
  TEST_ASSERT_EQUAL(PutResult::Stored, g_s->put("a", nullptr, 0, true, false));
  SlotCopy c;
  TEST_ASSERT_TRUE(g_s->take(c));
  TEST_ASSERT_EQUAL(0, c.payload.size());
  TEST_ASSERT_TRUE(c.retained);
}

// Take returns the oldest unread first; an overwrite keeps its first position.
void test_take_order()
{
  put("a", "1");
  put("b", "1");
  put("c", "1");
  put("a", "2");
  SlotCopy c;
  g_s->take(c);
  TEST_ASSERT_EQUAL_STRING("a", c.topic.c_str());
  put("a", "3");
  g_s->take(c);
  TEST_ASSERT_EQUAL_STRING("b", c.topic.c_str());
  g_s->take(c);
  TEST_ASSERT_EQUAL_STRING("c", c.topic.c_str());
  g_s->take(c);
  TEST_ASSERT_EQUAL_STRING("a", c.topic.c_str());
  TEST_ASSERT_EQUAL_STRING("3", c.payload.c_str());
  TEST_ASSERT_FALSE(g_s->take(c));
}

// Empty store: take returns false.
void test_take_empty()
{
  SlotCopy c;
  TEST_ASSERT_FALSE(g_s->take(c));
}

// The caller's allocator holds the table and one block per slot; the destructor releases every block.
void test_allocator_used_and_released()
{
  {
    SlotStore st(3, kPayloadMax, kTopicMax, Allocator{count_alloc, count_release});
    TEST_ASSERT_EQUAL(PutResult::Stored, st.put("a", "1", 1, false, false));
    TEST_ASSERT_EQUAL(PutResult::Stored, st.put("b", "1", 1, false, false));
    TEST_ASSERT_EQUAL(PutResult::Coalesced, st.put("a", "2", 1, false, false));
    TEST_ASSERT_EQUAL(3, g_allocs);
    TEST_ASSERT_EQUAL(0, g_frees);
    SlotCopy c;
    TEST_ASSERT_TRUE(st.take(c));
    TEST_ASSERT_EQUAL_STRING("a", c.topic.c_str());
    TEST_ASSERT_EQUAL_STRING("2", c.payload.c_str());
  }
  TEST_ASSERT_EQUAL(3, g_frees);
}

// A failed table or slot allocation stores nothing and counts Full; a later allocation works again.
void test_allocation_failure_full()
{
  g_fail_at = 1;
  SlotStore st(3, kPayloadMax, kTopicMax, Allocator{count_alloc, count_release});
  TEST_ASSERT_EQUAL(PutResult::Full, st.put("a", "1", 1, false, false));
  g_fail_at = 3;
  TEST_ASSERT_EQUAL(PutResult::Full, st.put("a", "1", 1, false, false));
  TEST_ASSERT_EQUAL(0, st.slots());
  TEST_ASSERT_EQUAL(PutResult::Stored, st.put("a", "1", 1, false, false));
  TEST_ASSERT_EQUAL(1, st.slots());
  TEST_ASSERT_EQUAL(2, st.counters().full);
}

// A topic at the 172-byte limit is stored and taken whole.
void test_longest_topic_round_trip()
{
  const std::string topic(kTopicMax, 't');
  TEST_ASSERT_EQUAL(PutResult::Stored, put(topic, "x"));
  SlotCopy c;
  TEST_ASSERT_TRUE(g_s->take(c));
  TEST_ASSERT_EQUAL_STRING(topic.c_str(), c.topic.c_str());
}

// take_into copies topic (NUL-terminated), payload and retain flag into fixed buffers and marks the slot read.
void test_take_into_copies()
{
  put("t/1", "abc", true);
  char topic[8] = {};
  char payload[4] = {};
  SlotBuffer b{topic, sizeof topic, payload, sizeof payload};
  TEST_ASSERT_TRUE(g_s->take_into(b));
  TEST_ASSERT_EQUAL_STRING("t/1", topic);
  TEST_ASSERT_EQUAL(3, b.len);
  TEST_ASSERT_EQUAL_MEMORY("abc", payload, 3);
  TEST_ASSERT_TRUE(b.retained);
  TEST_ASSERT_FALSE(g_s->take_into(b));
}

// take_into refuses buffers one byte too small (topic without room for the NUL, payload) and keeps the slot dirty.
void test_take_into_too_small_keeps_dirty()
{
  put("abc", "1234");
  char topic[4] = {};
  char payload[4] = {};
  SlotBuffer small_topic{topic, 3, payload, sizeof payload};
  TEST_ASSERT_FALSE(g_s->take_into(small_topic));
  SlotBuffer small_payload{topic, sizeof topic, payload, 3};
  TEST_ASSERT_FALSE(g_s->take_into(small_payload));
  SlotBuffer fits{topic, sizeof topic, payload, sizeof payload};
  TEST_ASSERT_TRUE(g_s->take_into(fits));
  TEST_ASSERT_EQUAL_STRING("abc", topic);
  TEST_ASSERT_EQUAL(4, fits.len);
}

// Runs the slot store tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_take_into_copies);
  RUN_TEST(test_take_into_too_small_keeps_dirty);
  RUN_TEST(test_allocator_used_and_released);
  RUN_TEST(test_allocation_failure_full);
  RUN_TEST(test_longest_topic_round_trip);
  RUN_TEST(test_overwrite_coalesced);
  RUN_TEST(test_overwrite_after_read_stored);
  RUN_TEST(test_oversize_payload_boundary);
  RUN_TEST(test_oversize_keeps_existing);
  RUN_TEST(test_topic_boundary);
  RUN_TEST(test_fragmented);
  RUN_TEST(test_full);
  RUN_TEST(test_empty_payload_stored);
  RUN_TEST(test_take_order);
  RUN_TEST(test_take_empty);
  return UNITY_END();
}
