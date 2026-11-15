// Tests of lib/clu/object_table: objects get memory only when created, the index grows on demand, the table
// maximum and an allocation failure give nullptr, and clear() (script reload) frees every block.
// Run: bash .claude/skills/openclu-coding/test.sh test_object_table

#include <unity.h>

#include <cstdlib>
#include <cstring>

#include "object_table.h"

namespace
{

// Allocation counters of the injected test allocator and the number of calls that may still succeed.
int s_allocs = 0;
int s_frees = 0;
int s_budget = 1000;

// Test allocator: refuses when the budget is spent, otherwise malloc with a non-zero fill so the test
// sees that object_table zeroes the block itself (the firmware allocator does not zero).
void *test_allocate(std::size_t bytes, const char *name)
{
  (void)name;
  if (s_budget <= 0)
  {
    return nullptr;
  }
  s_budget -= 1;
  s_allocs += 1;
  void *mem = std::malloc(bytes);
  if (mem != nullptr)
  {
    std::memset(mem, 0xA5, bytes);
  }
  return mem;
}

// Test release: counts and frees.
void test_release(void *ptr)
{
  s_frees += 1;
  std::free(ptr);
}

// Object with default member values, as the plugin slots have.
struct Item
{
  int value = 7;
  char text[8] = {};
};

} // namespace

// Unity hook: fresh counters and the test allocator before every test.
void setUp()
{
  s_allocs = 0;
  s_frees = 0;
  s_budget = 1000;
  object_table::set_allocator(&test_allocate, &test_release);
}

// Unity hook: back to the std default.
void tearDown()
{
  object_table::set_allocator(nullptr, nullptr);
}

// An empty table holds no memory at all.
void test_empty_table_allocates_nothing()
{
  object_table::ObjectTable<Item> table{"t", 64};
  TEST_ASSERT_NULL(table.find(3));
  TEST_ASSERT_EQUAL_size_t(0, table.count());
  TEST_ASSERT_EQUAL_INT(0, s_allocs);
  table.clear();
  TEST_ASSERT_EQUAL_INT(0, s_frees);
}

// The first object takes its block and the index; later finds return the same, value-initialised object.
void test_create_find_and_defaults()
{
  object_table::ObjectTable<Item> table{"t", 64};
  Item *a = table.find_or_create(10);
  TEST_ASSERT_NOT_NULL(a);
  TEST_ASSERT_EQUAL_INT(7, a->value);
  TEST_ASSERT_EQUAL_STRING("", a->text);
  TEST_ASSERT_EQUAL_INT(2, s_allocs); // index + object
  TEST_ASSERT_EQUAL_PTR(a, table.find(10));
  TEST_ASSERT_EQUAL_PTR(a, table.find_or_create(10));
  TEST_ASSERT_EQUAL_INT(2, s_allocs);
  TEST_ASSERT_EQUAL_INT(10, table.key_at(0));
  TEST_ASSERT_EQUAL_PTR(a, table.at(0));
  TEST_ASSERT_NULL(table.at(1));
  TEST_ASSERT_EQUAL_INT(-1, table.key_at(1));
  table.clear();
}

// The index doubles from kInitialCapacity up to the maximum; objects stay where they are.
void test_index_grows_and_keeps_objects()
{
  object_table::ObjectTable<Item> table{"t", 6};
  Item *first = table.find_or_create(0);
  for (int k = 1; k < 6; ++k)
  {
    TEST_ASSERT_NOT_NULL(table.find_or_create(k));
  }
  TEST_ASSERT_EQUAL_size_t(6, table.count());
  TEST_ASSERT_EQUAL_size_t(6, table.capacity()); // 4 doubled to 8, capped at 6
  TEST_ASSERT_EQUAL_PTR(first, table.find(0));
  TEST_ASSERT_NULL(table.find_or_create(99)); // full
  TEST_ASSERT_EQUAL_size_t(6, table.count());
  table.clear();
}

// clear() (script reload) frees every object and the index; the table is usable again.
void test_clear_frees_everything()
{
  object_table::ObjectTable<Item> table{"t", 64};
  for (int k = 0; k < 5; ++k)
  {
    table.find_or_create(k);
  }
  TEST_ASSERT_EQUAL_size_t(6, object_table::live_blocks()); // 5 objects + the index (grown 4 -> 8)
  table.clear();
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
  TEST_ASSERT_EQUAL_INT(s_allocs, s_frees);
  TEST_ASSERT_EQUAL_size_t(0, table.count());
  TEST_ASSERT_NULL(table.find(1));
  TEST_ASSERT_NOT_NULL(table.find_or_create(1));
  table.clear();
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
}

// Without memory for the object or for the index nothing is created and nothing leaks.
void test_allocation_failure_gives_null()
{
  object_table::ObjectTable<Item> table{"t", 64};
  s_budget = 1; // index succeeds, object fails
  TEST_ASSERT_NULL(table.find_or_create(1));
  TEST_ASSERT_EQUAL_size_t(0, table.count());
  s_budget = 0; // nothing at all
  TEST_ASSERT_NULL(table.find_or_create(2));
  table.clear();
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
}

// allocate_zeroed() zeroes the block even when the allocator does not.
void test_allocate_zeroed_clears_memory()
{
  auto *p = static_cast<unsigned char *>(object_table::allocate_zeroed(16, "z"));
  TEST_ASSERT_NOT_NULL(p);
  for (int i = 0; i < 16; ++i)
  {
    TEST_ASSERT_EQUAL_UINT8(0, p[i]);
  }
  object_table::release(p);
  object_table::release(nullptr);
  TEST_ASSERT_NULL(object_table::allocate_zeroed(0, "z"));
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
}

// collect() lists a table only while it holds memory, with count, item size, index bytes and maximum.
void test_collect_reports_tables_with_memory()
{
  object_table::UseStats out[4];
  object_table::ObjectTable<Item> table{"tbl", 10};
  TEST_ASSERT_EQUAL_size_t(0, object_table::collect(out, 4)); // nothing allocated yet
  table.find_or_create(1);
  table.find_or_create(2);
  TEST_ASSERT_EQUAL_size_t(1, object_table::collect(out, 4));
  TEST_ASSERT_EQUAL_STRING("tbl", out[0].name);
  TEST_ASSERT_EQUAL_size_t(2, out[0].count);
  TEST_ASSERT_EQUAL_size_t(sizeof(Item), out[0].item_bytes);
  TEST_ASSERT_EQUAL_size_t(object_table::kInitialCapacity * (sizeof(void *) * 2), out[0].index_bytes);
  TEST_ASSERT_EQUAL_size_t(10, out[0].max_count);
  table.clear();
  TEST_ASSERT_EQUAL_size_t(0, object_table::collect(out, 4)); // reload: off the list
  table.find_or_create(3);
  TEST_ASSERT_EQUAL_size_t(1, object_table::collect(out, 4)); // back after the next object
  TEST_ASSERT_EQUAL_size_t(1, out[0].count);
  table.clear();
}

// Two tables keep the order of their first allocation; `max` limits the output; a destroyed table
// leaves the list.
void test_collect_order_and_limit()
{
  object_table::UseStats out[2];
  object_table::ObjectTable<Item> first{"first", 4};
  {
    object_table::ObjectTable<Item> second{"second", 4};
    second.find_or_create(1);
    first.find_or_create(1);
    TEST_ASSERT_EQUAL_size_t(2, object_table::collect(out, 2));
    TEST_ASSERT_EQUAL_STRING("second", out[0].name);
    TEST_ASSERT_EQUAL_STRING("first", out[1].name);
    TEST_ASSERT_EQUAL_size_t(1, object_table::collect(out, 1));
    second.clear();
  }
  TEST_ASSERT_EQUAL_size_t(1, object_table::collect(out, 2));
  TEST_ASSERT_EQUAL_STRING("first", out[0].name);
  first.clear();
}

// Named blocks are counted per kind (count, item size) and leave the list when the last one is freed.
void test_blocks_counted_per_kind()
{
  object_table::UseStats out[4];
  void *a = object_table::allocate_block(100, "freedraw");
  void *b = object_table::allocate_block(100, "freedraw");
  void *c = object_table::allocate_block(60, "storage");
  TEST_ASSERT_EQUAL_size_t(2, object_table::collect(out, 4));
  TEST_ASSERT_EQUAL_STRING("freedraw", out[0].name);
  TEST_ASSERT_EQUAL_size_t(2, out[0].count);
  TEST_ASSERT_EQUAL_size_t(100, out[0].item_bytes);
  TEST_ASSERT_EQUAL_size_t(0, out[0].index_bytes);
  TEST_ASSERT_EQUAL_STRING("storage", out[1].name);
  TEST_ASSERT_EQUAL_size_t(1, out[1].count);
  object_table::release_block(a, 100, "freedraw");
  TEST_ASSERT_EQUAL_size_t(2, object_table::collect(out, 4));
  TEST_ASSERT_EQUAL_size_t(1, out[0].count);
  object_table::release_block(b, 100, "freedraw");
  object_table::release_block(c, 60, "storage");
  object_table::release_block(nullptr, 1, "storage");
  TEST_ASSERT_EQUAL_size_t(0, object_table::collect(out, 4));
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
}

// More kinds than counters: the block is still allocated, the kind is not counted, dropped_kinds() rises.
void test_block_kinds_full()
{
  static const char *const kNames[object_table::kMaxBlockKinds + 1] = {"k0", "k1", "k2", "k3", "k4",
                                                                      "k5", "k6", "k7", "k8"};
  void *blocks[object_table::kMaxBlockKinds + 1];
  const std::size_t before = object_table::dropped_kinds();
  for (std::size_t i = 0; i <= object_table::kMaxBlockKinds; ++i)
  {
    blocks[i] = object_table::allocate_block(8, kNames[i]);
    TEST_ASSERT_NOT_NULL(blocks[i]);
  }
  TEST_ASSERT_EQUAL_size_t(before + 1, object_table::dropped_kinds());
  object_table::UseStats out[object_table::kMaxBlockKinds + 1];
  TEST_ASSERT_EQUAL_size_t(object_table::kMaxBlockKinds, object_table::collect(out, object_table::kMaxBlockKinds + 1));
  for (std::size_t i = 0; i <= object_table::kMaxBlockKinds; ++i)
  {
    object_table::release_block(blocks[i], 8, kNames[i]);
  }
  TEST_ASSERT_EQUAL_size_t(0, object_table::collect(out, object_table::kMaxBlockKinds + 1));
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
}

// A half allocator pair (only allocate or only release) restores the std default for both: the test allocator is
// not called and the block still comes back zeroed.
void test_half_allocator_pair_uses_default()
{
  object_table::set_allocator(&test_allocate, nullptr);
  void *a = object_table::allocate_zeroed(16, "half");
  TEST_ASSERT_NOT_NULL(a);
  object_table::release(a);
  object_table::set_allocator(nullptr, &test_release);
  void *b = object_table::allocate_zeroed(16, "half");
  TEST_ASSERT_NOT_NULL(b);
  object_table::release(b);
  TEST_ASSERT_EQUAL_INT(0, s_allocs);
  TEST_ASSERT_EQUAL_INT(0, s_frees);
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
}

// allocate_block() without memory or for 0 bytes gives nullptr and counts nothing; collect() with room for fewer
// entries than kinds stops at its limit.
void test_block_without_memory_and_collect_limit()
{
  object_table::UseStats out[2];
  s_budget = 0;
  TEST_ASSERT_NULL(object_table::allocate_block(32, "nomem"));
  s_budget = 1000;
  TEST_ASSERT_NULL(object_table::allocate_block(0, "nomem"));
  TEST_ASSERT_EQUAL_size_t(0, object_table::collect(out, 2));
  void *a = object_table::allocate_block(8, "first");
  void *b = object_table::allocate_block(8, "second");
  TEST_ASSERT_EQUAL_size_t(1, object_table::collect(out, 1));
  TEST_ASSERT_EQUAL_STRING("first", out[0].name);
  object_table::release_block(a, 8, "first");
  object_table::release_block(b, 8, "second");
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
}

// release_block() with a size above the counted bytes floors the kind's bytes at 0 instead of wrapping; the kind
// stays counted while a block of it is held.
void test_release_block_size_floor()
{
  object_table::UseStats out[2];
  void *a = object_table::allocate_block(10, "floor");
  void *b = object_table::allocate_block(10, "floor");
  object_table::release_block(a, 50, "floor");
  TEST_ASSERT_EQUAL_size_t(1, object_table::collect(out, 2));
  TEST_ASSERT_EQUAL_size_t(1, out[0].count);
  TEST_ASSERT_EQUAL_size_t(0, out[0].item_bytes);
  object_table::release_block(b, 10, "floor");
  TEST_ASSERT_EQUAL_size_t(0, object_table::collect(out, 2));
}

// release(nullptr) is ignored: no release call, live count unchanged.
void test_release_null_is_ignored()
{
  void *a = object_table::allocate_zeroed(8, "null");
  object_table::release(nullptr);
  TEST_ASSERT_EQUAL_size_t(1, object_table::live_blocks());
  TEST_ASSERT_EQUAL_INT(0, s_frees);
  object_table::release(a);
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
}

// An uncounted kind (no free counter when it was allocated) is only freed by release_block(): the counted kinds
// keep their counts.
void test_release_block_uncounted_kind_only_frees()
{
  static const char *const kNames[object_table::kMaxBlockKinds] = {"u0", "u1", "u2", "u3", "u4", "u5", "u6", "u7"};
  void *blocks[object_table::kMaxBlockKinds];
  for (std::size_t i = 0; i < object_table::kMaxBlockKinds; ++i)
  {
    blocks[i] = object_table::allocate_block(8, kNames[i]);
  }
  void *extra = object_table::allocate_block(8, "extra");
  TEST_ASSERT_NOT_NULL(extra);
  object_table::release_block(extra, 8, "extra");
  TEST_ASSERT_EQUAL_size_t(object_table::kMaxBlockKinds, object_table::live_blocks());
  object_table::UseStats out[object_table::kMaxBlockKinds];
  TEST_ASSERT_EQUAL_size_t(object_table::kMaxBlockKinds, object_table::collect(out, object_table::kMaxBlockKinds));
  TEST_ASSERT_EQUAL_size_t(1, out[0].count);
  for (std::size_t i = 0; i < object_table::kMaxBlockKinds; ++i)
  {
    object_table::release_block(blocks[i], 8, kNames[i]);
  }
  TEST_ASSERT_EQUAL_size_t(0, object_table::live_blocks());
}

// A full table refuses a new key but still finds the existing ones; the index of a maximum that is not a power of
// two stops at the maximum; at() and key_at() out of range give nullptr and -1.
void test_full_table_and_out_of_range()
{
  object_table::ObjectTable<Item> table{"full", 5};
  for (int key = 0; key < 5; ++key)
  {
    TEST_ASSERT_NOT_NULL(table.find_or_create(key * 10));
  }
  TEST_ASSERT_EQUAL_size_t(5, table.capacity());
  TEST_ASSERT_NULL(table.find_or_create(99));
  TEST_ASSERT_NOT_NULL(table.find_or_create(40));
  TEST_ASSERT_EQUAL_size_t(5, table.count());
  TEST_ASSERT_NULL(table.at(5));
  TEST_ASSERT_EQUAL_INT(-1, table.key_at(5));
  TEST_ASSERT_EQUAL_INT(40, table.key_at(4));
  table.clear();
}

// clear() of a table in the middle of the collect() list keeps the order of the others; clear() of a table that
// holds no memory changes nothing.
void test_unlink_middle_table()
{
  object_table::ObjectTable<Item> a{"a", 4};
  object_table::ObjectTable<Item> b{"b", 4};
  object_table::ObjectTable<Item> c{"c", 4};
  object_table::ObjectTable<Item> idle{"idle", 4};
  a.find_or_create(1);
  b.find_or_create(1);
  c.find_or_create(1);
  idle.clear();
  b.clear();
  object_table::UseStats out[4];
  TEST_ASSERT_EQUAL_size_t(2, object_table::collect(out, 4));
  TEST_ASSERT_EQUAL_STRING("a", out[0].name);
  TEST_ASSERT_EQUAL_STRING("c", out[1].name);
  a.clear();
  c.clear();
  TEST_ASSERT_EQUAL_size_t(0, object_table::collect(out, 4));
}

// Unity runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_empty_table_allocates_nothing);
  RUN_TEST(test_create_find_and_defaults);
  RUN_TEST(test_index_grows_and_keeps_objects);
  RUN_TEST(test_clear_frees_everything);
  RUN_TEST(test_allocation_failure_gives_null);
  RUN_TEST(test_allocate_zeroed_clears_memory);
  RUN_TEST(test_collect_reports_tables_with_memory);
  RUN_TEST(test_collect_order_and_limit);
  RUN_TEST(test_blocks_counted_per_kind);
  RUN_TEST(test_block_kinds_full);
  RUN_TEST(test_half_allocator_pair_uses_default);
  RUN_TEST(test_block_without_memory_and_collect_limit);
  RUN_TEST(test_release_block_size_floor);
  RUN_TEST(test_release_null_is_ignored);
  RUN_TEST(test_release_block_uncounted_kind_only_frees);
  RUN_TEST(test_full_table_and_out_of_range);
  RUN_TEST(test_unlink_middle_table);
  return UNITY_END();
}
