// Native tests of the class table storage of the class catalogue (lib/clu/grenton_runtime/src/class_catalog.h, 0.2.7):
// the table is allocated once, by the first registration, through the injected host allocator.  A test binary of
// its own, so no other test registered a class before.
// Run: bash .claude/skills/openclu-coding/test.sh test_class_catalog_storage

#include <unity.h>

#include <cstdlib>

#include "class_catalog.h"

namespace
{
// Calls of the fake allocator and whether it refuses.
int s_calls = 0;
bool s_refuse = false;

// Fake host allocator: counts calls, refuses while s_refuse is set.
void *fake_alloc(std::size_t bytes)
{
  ++s_calls;
  return s_refuse ? nullptr : std::malloc(bytes);
}

// Class plugin with number `id`.
grenton::runtime::ClassPlugin plugin(int id)
{
  grenton::runtime::ClassPlugin p;
  p.class_id = id;
  p.name = "test";
  return p;
}
} // namespace

// Unity hooks (the catalogue state is shared on purpose: the tests run in order).
void setUp() {}
void tearDown() {}

// Without memory the registration fails and the catalogue stays empty; the allocator was asked.
void test_no_memory_refuses_registration()
{
  grenton::runtime::set_class_allocator(fake_alloc);
  s_refuse = true;
  TEST_ASSERT_FALSE(grenton::runtime::register_class(plugin(1)));
  TEST_ASSERT_EQUAL(1, s_calls);
  TEST_ASSERT_EQUAL(0, grenton::runtime::class_count());
  TEST_ASSERT_NULL(grenton::runtime::find_class(1));
}

// The first successful registration allocates the table through the host allocator, the next one reuses it.
void test_table_allocated_once_by_host_allocator()
{
  s_refuse = false;
  s_calls = 0;
  TEST_ASSERT_TRUE(grenton::runtime::register_class(plugin(1)));
  TEST_ASSERT_EQUAL(1, s_calls);
  TEST_ASSERT_TRUE(grenton::runtime::register_class(plugin(2)));
  TEST_ASSERT_EQUAL(1, s_calls);
  TEST_ASSERT_EQUAL(2, grenton::runtime::class_count());
  TEST_ASSERT_EQUAL(2, grenton::runtime::find_class(2)->class_id);
  // Slots past the registered ones were constructed with the defaults (empty name, no features).
  TEST_ASSERT_EQUAL(1, grenton::runtime::class_at(0)->class_id);
  TEST_ASSERT_NULL(grenton::runtime::class_at(2));
}

// Unity entry point.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_no_memory_refuses_registration);
  RUN_TEST(test_table_allocated_once_by_host_allocator);
  return UNITY_END();
}
