// Purpose: native tests of lib/clu/clu_engine_core storage_store.h, the Lua-free user store of the Storage object
// shared by the Lua engine and the static engine: the key list text of every box kind, the poll group walk with its
// wrap and the poll round, the feature registration, the overflow lines, the budget, the injected allocator and the
// snapshot round trip.  No Lua state is used.
// Run: bash .claude/skills/openclu-coding/test.sh test_storage_store

#include "storage_store.h"

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace store = grenton::runtime::storage_store;

namespace
{

// Blocks taken through the counting allocator.
int g_blocks = 0;

// Counting allocator (the hook the engines inject).
void *counting_allocate(std::size_t bytes, const char *)
{
  ++g_blocks;
  return std::malloc(bytes);
}

// Allocator without memory (refuses every block).
void *refusing_allocate(std::size_t, const char *)
{
  return nullptr;
}

// Release of counting_allocate().
void counting_release(void *block, std::size_t, const char *)
{
  --g_blocks;
  std::free(block);
}

// TextSink into a std::string.
void to_string(void *ud, const char *text, std::size_t n)
{
  static_cast<std::string *>(ud)->append(text, n);
}

// The key list as text.
std::string keys()
{
  std::string out;
  store::key_list(&to_string, &out);
  return out;
}

// Snapshot bytes of the writer.
std::vector<std::uint8_t> g_file;
std::size_t g_read_at = 0;

// WriteFn into g_file.
bool write_file(const std::uint8_t *data, std::size_t n, void *)
{
  g_file.insert(g_file.end(), data, data + n);
  return true;
}

// ReadFn from g_file.
std::size_t read_file(std::uint8_t *dst, std::size_t n, void *)
{
  const std::size_t left = g_file.size() - g_read_at;
  const std::size_t take = n < left ? n : left;
  std::memcpy(dst, g_file.data() + g_read_at, take);
  g_read_at += take;
  return take;
}

} // namespace

// A fresh store with the counting allocator and no budget.
void setUp()
{
  store::set_allocator(&counting_allocate, &counting_release);
  store::clear();
  store::set_budget(0);
}

// Every block back.
void tearDown()
{
  store::clear();
}

// Keys: bool, number (%.20g), text in quotes, integer without a value text; "{}" when empty.
void test_key_list_of_every_kind()
{
  TEST_ASSERT_EQUAL_STRING("{}", keys().c_str());
  const std::uint8_t on = 1;
  const double number = 0.5;
  const std::int64_t integer = 7;
  store::add_key("b", store::kKindBool, &on, 1);
  store::add_key("n", store::kKindNumber, &number, sizeof number);
  store::add_key("s", store::kKindText, "abc", 3);
  store::add_key("i", store::kKindInteger, &integer, sizeof integer);
  TEST_ASSERT_EQUAL_STRING("{{\"b\",true},{\"n\",0.5},{\"s\",\"abc\"},{\"i\",}}", keys().c_str());
}

// A replaced box moves to the end; an equal value changes nothing; remove reports whether a box went.
void test_replace_and_remove()
{
  store::add_key("a", store::kKindText, "1", 1);
  store::add_key("b", store::kKindText, "2", 1);
  store::note_snapshot_saved();
  TEST_ASSERT_EQUAL(store::kAddOk, store::add_key("a", store::kKindText, "1", 1));
  TEST_ASSERT_FALSE(store::is_dirty());
  store::add_key("a", store::kKindText, "3", 1);
  TEST_ASSERT_TRUE(store::is_dirty());
  TEST_ASSERT_EQUAL_STRING("{{\"b\",\"2\"},{\"a\",\"3\"}}", keys().c_str());
  TEST_ASSERT_TRUE(store::remove_box("b", 1));
  TEST_ASSERT_FALSE(store::remove_box("b", 1));
  TEST_ASSERT_EQUAL_STRING("{{\"a\",\"3\"}}", keys().c_str());
}

// The budget counts kRecordHead + key + value; one byte above it fails; a key of 101 bytes is refused.
void test_budget_and_key_limit()
{
  store::set_budget(store::kRecordHead + 1 + 3);
  TEST_ASSERT_EQUAL(store::kAddOk, store::add_key("k", store::kKindText, "abc", 3));
  TEST_ASSERT_EQUAL(store::kAddFailed, store::add_key("k", store::kKindText, "abcd", 4));
  const std::string long_key(store::kKeyMax + 1, 'x');
  TEST_ASSERT_EQUAL(store::kAddKeyTooLong, store::add_key(long_key.c_str(), store::kKindText, "a", 1));
  TEST_ASSERT_EQUAL(static_cast<int>(store::kRecordHead + 4), static_cast<int>(store::used_bytes()));
}

// Features get ids 1.. and are not added twice by feature_known; poll groups of 25 wrap to the first.
void test_poll_groups_wrap()
{
  char key[8];
  for (int i = 0; i < 30; ++i)
  {
    std::snprintf(key, sizeof key, "f%d", i);
    TEST_ASSERT_TRUE(store::add_feature(key));
  }
  TEST_ASSERT_TRUE(store::feature_known("f29"));
  TEST_ASSERT_FALSE(store::feature_known("f30"));
  TEST_ASSERT_EQUAL(30, store::feature_count());
  TEST_ASSERT_EQUAL_STRING("f0", store::poll_group_start()->key());
  TEST_ASSERT_EQUAL_STRING("f25", store::poll_group_start()->key());
  TEST_ASSERT_EQUAL_STRING("f0", store::poll_group_start()->key());
  TEST_ASSERT_EQUAL(26, store::poll_group_start()->id);
}

// No features: no poll group.
void test_poll_without_features()
{
  TEST_ASSERT_NULL(store::poll_group_start());
}

// Save, a store from scratch, load: the same boxes, not dirty; a changed byte is Corrupt and leaves it empty.
void test_snapshot_round_trip()
{
  const double number = 21.5;
  store::add_key("t", store::kKindNumber, &number, sizeof number);
  store::add_key("s", store::kKindText, "x", 1);
  g_file.clear();
  TEST_ASSERT_TRUE(store::write_snapshot(&write_file, nullptr));
  store::clear();
  g_read_at = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(store::LoadResult::Loaded),
                    static_cast<int>(store::load_snapshot(&read_file, nullptr, g_file.size())));
  TEST_ASSERT_FALSE(store::is_dirty());
  TEST_ASSERT_EQUAL_STRING("{{\"t\",21.5},{\"s\",\"x\"}}", keys().c_str());
  g_file[g_file.size() - 5] ^= 0x01;
  g_read_at = 0;
  TEST_ASSERT_EQUAL(static_cast<int>(store::LoadResult::Corrupt),
                    static_cast<int>(store::load_snapshot(&read_file, nullptr, g_file.size())));
  TEST_ASSERT_EQUAL_STRING("{}", keys().c_str());
}

// Without memory for the new box the existing key keeps its value and the store stays unchanged.
void test_replace_without_memory_keeps_old_value()
{
  store::add_key("a", store::kKindText, "1", 1);
  store::note_snapshot_saved();
  const std::size_t used = store::used_bytes();
  store::set_allocator(&refusing_allocate, &counting_release);
  TEST_ASSERT_EQUAL(store::kAddFailed, store::add_key("a", store::kKindText, "22", 2));
  store::set_allocator(&counting_allocate, &counting_release);
  TEST_ASSERT_EQUAL_STRING("{{\"a\",\"1\"}}", keys().c_str());
  TEST_ASSERT_EQUAL(static_cast<int>(used), static_cast<int>(store::used_bytes()));
  TEST_ASSERT_FALSE(store::is_dirty());
}

// Every block comes from the injected allocator and goes back with clear().
void test_blocks_from_the_allocator()
{
  g_blocks = 0;
  store::add_key("a", store::kKindText, "1", 1);
  store::add_feature("a");
  TEST_ASSERT_EQUAL(2, g_blocks);
  store::clear();
  TEST_ASSERT_EQUAL(0, g_blocks);
}

// ValueOf of the poll tests: "a" an integer 7, "b" none (no plain value), anything else the text "t".
void poll_value(void *ud, const char *key, store::FeatureValue &out)
{
  static std::int64_t seven = 7;
  ++*static_cast<int *>(ud);
  if (std::strcmp(key, "a") == 0)
  {
    out = store::FeatureValue{store::kKindInteger, &seven, sizeof seven};
  }
  else if (std::strcmp(key, "b") != 0)
  {
    out = store::FeatureValue{store::kKindText, "t", 1};
  }
}

// A poll round stores every feature with a plain value and skips the others; a store over the budget reports the
// overflow.
void test_poll_round_stores_values()
{
  store::register_key("a");
  store::register_key("b");
  store::register_key("c");
  int reads = 0;
  TEST_ASSERT_FALSE(store::poll_round(&poll_value, &reads));
  TEST_ASSERT_EQUAL(3, reads);
  TEST_ASSERT_EQUAL_STRING("{{\"a\",},{\"c\",\"t\"}}", keys().c_str());
  store::clear();
  store::register_key("c");
  store::set_budget(store::kRecordHead);
  TEST_ASSERT_TRUE(store::poll_round(&poll_value, &reads));
}

// register_key adds a feature once and gives the stored box back for the restore.
void test_register_key_returns_box()
{
  TEST_ASSERT_NULL(store::register_key("k"));
  store::add_key("k", store::kKindText, "v", 1);
  const store::Box *box = store::register_key("k");
  TEST_ASSERT_NOT_NULL(box);
  TEST_ASSERT_EQUAL(1, store::feature_count());
  TEST_ASSERT_EQUAL_STRING("v", reinterpret_cast<const char *>(box->value()));
}

// The overflow lines: the CLU line once per episode while logging is on, none while it is off (the episode then starts
// again), the developer line when a round stores again.
void test_overflow_lines()
{
  store::OverflowLines l = store::overflow_step(true, true);
  TEST_ASSERT_TRUE(l.clu && !l.gone);
  l = store::overflow_step(true, true);
  TEST_ASSERT_FALSE(l.clu || l.gone);
  l = store::overflow_step(false, true);
  TEST_ASSERT_TRUE(l.gone && !l.clu);
  l = store::overflow_step(false, true);
  TEST_ASSERT_FALSE(l.clu || l.gone);
  l = store::overflow_step(true, false);
  TEST_ASSERT_FALSE(l.clu || l.gone);
  l = store::overflow_step(true, true);
  TEST_ASSERT_TRUE(l.clu);
}

// Runs every test.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_key_list_of_every_kind);
  RUN_TEST(test_replace_and_remove);
  RUN_TEST(test_budget_and_key_limit);
  RUN_TEST(test_replace_without_memory_keeps_old_value);
  RUN_TEST(test_poll_groups_wrap);
  RUN_TEST(test_poll_without_features);
  RUN_TEST(test_snapshot_round_trip);
  RUN_TEST(test_blocks_from_the_allocator);
  RUN_TEST(test_poll_round_stores_values);
  RUN_TEST(test_register_key_returns_box);
  RUN_TEST(test_overflow_lines);
  return UNITY_END();
}
