// Native tests of lib/proto/grenton_proto deferred_req.h (deferred req: senders per Lua job, Z-874 A3-09).
// Run: bash .claude/skills/openclu-coding/test.sh test_deferred_req

#include <unity.h>

#include <cstdint>
#include <span>

#include "deferred_req.h"

namespace
{
// Entry of the shape the firmware uses (route reduced to a port number).
struct Entry
{
  bool used = false;
  std::uint32_t job = 0;
  std::uint32_t session = 0;
  int route = 0;
};

Entry g_table[4];

// Defers job `job` of `session` on `route`; fails the test when the table is full.
void defer(std::uint32_t job, std::uint32_t session, int route)
{
  Entry *e = grenton::proto::deferred_free(std::span<Entry>(g_table));
  TEST_ASSERT_NOT_NULL(e);
  *e = {true, job, session, route};
}

// Route the answer of `job` goes to (the entry is freed), -1 when none.
int answer(std::uint32_t job)
{
  Entry *e = grenton::proto::deferred_find(std::span<Entry>(g_table), job);
  if (e == nullptr)
  {
    return -1;
  }
  const int route = e->route;
  *e = {};
  return route;
}
} // namespace

// Empties the table.
void setUp()
{
  for (Entry &e : g_table)
  {
    e = {};
  }
}

// Nothing to clean.
void tearDown() {}

// Two pending req: of one session on two routes: each answer goes to its own route.
void test_same_session_own_routes()
{
  defer(11, 7, 4344);
  defer(12, 7, 5000);
  TEST_ASSERT_EQUAL_INT(4344, answer(11));
  TEST_ASSERT_EQUAL_INT(5000, answer(12));
  TEST_ASSERT_EQUAL_INT(-1, answer(11));
}

// The same two finishing in reverse order still go to their own routes.
void test_same_session_reverse_order()
{
  defer(11, 7, 4344);
  defer(12, 7, 5000);
  TEST_ASSERT_EQUAL_INT(5000, answer(12));
  TEST_ASSERT_EQUAL_INT(4344, answer(11));
}

// The sweep frees only the job the Vm no longer knows; job 0 never matches.
void test_sweep_frees_only_gone_job()
{
  defer(11, 7, 4344);
  defer(12, 7, 5000);
  const int freed =
      grenton::proto::deferred_sweep(std::span<Entry>(g_table), [](std::uint32_t job) { return job != 11; });
  TEST_ASSERT_EQUAL_INT(1, freed);
  TEST_ASSERT_EQUAL_INT(-1, answer(11));
  TEST_ASSERT_EQUAL_INT(5000, answer(12));
  TEST_ASSERT_EQUAL_INT(-1, answer(0));
}

// A full table gives no free entry.
void test_full_table()
{
  for (std::uint32_t j = 1; j <= 4; ++j)
  {
    defer(j, 1, 1);
  }
  TEST_ASSERT_NULL(grenton::proto::deferred_free(std::span<Entry>(g_table)));
}

// Runs the tests of this suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_same_session_own_routes);
  RUN_TEST(test_same_session_reverse_order);
  RUN_TEST(test_sweep_frees_only_gone_job);
  RUN_TEST(test_full_table);
  return UNITY_END();
}
