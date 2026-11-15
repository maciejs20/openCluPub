// Native tests of the per-identity Grenton volumes (lib/clu/clu_volume_owner): the boot plan from the marker, the
// stash paths and the swap step of one entry, including the states an interrupted swap leaves.
// Run: bash .claude/skills/openclu-coding/test.sh test_clu_volume_owner

#include "clu_volume_owner.h"

#include <unity.h>

using clu_volume_owner::entry_actions;
using clu_volume_owner::EntryActions;
using clu_volume_owner::EntryState;
using clu_volume_owner::Plan;

// Unity hooks (nothing to set up).
void setUp() {}
void tearDown() {}

namespace
{

// Checks the three renames of `a`.
void expect(const EntryActions &a, bool remove_live, bool live_to_old, bool new_to_live)
{
  TEST_ASSERT_EQUAL(remove_live, a.remove_live);
  TEST_ASSERT_EQUAL(live_to_old, a.live_to_old);
  TEST_ASSERT_EQUAL(new_to_live, a.new_to_live);
}

// No marker claims the live volumes; the same identity keeps them; another one swaps; a line end is ignored.
void test_plan_from_marker()
{
  TEST_ASSERT_TRUE(clu_volume_owner::plan(nullptr, "clu") == Plan::Claim);
  TEST_ASSERT_TRUE(clu_volume_owner::plan("", "clu") == Plan::Claim);
  TEST_ASSERT_TRUE(clu_volume_owner::plan("\n", "clu") == Plan::Claim);
  TEST_ASSERT_TRUE(clu_volume_owner::plan("clu", "clu") == Plan::Keep);
  TEST_ASSERT_TRUE(clu_volume_owner::plan("clu\r\n", "clu") == Plan::Keep);
  TEST_ASSERT_TRUE(clu_volume_owner::plan("clu", "gate-modbus") == Plan::Swap);
  TEST_ASSERT_TRUE(clu_volume_owner::plan("gate-modbus\n", "clu") == Plan::Swap);
  TEST_ASSERT_TRUE(clu_volume_owner::plan("cl", "clu") == Plan::Swap);
  TEST_ASSERT_TRUE(clu_volume_owner::plan("clux", "clu") == Plan::Swap);
}

// Stash paths of both identities; a path that does not fit or a missing text is refused.
void test_stash_path()
{
  char path[32];
  TEST_ASSERT_TRUE(clu_volume_owner::stash_path(path, sizeof path, "gate-modbus", "/a"));
  TEST_ASSERT_EQUAL_STRING("/identity/gate-modbus/a", path);
  TEST_ASSERT_TRUE(clu_volume_owner::stash_path(path, sizeof path, "clu", "/label_m"));
  TEST_ASSERT_EQUAL_STRING("/identity/clu/label_m", path);
  char exact[24];
  TEST_ASSERT_TRUE(clu_volume_owner::stash_path(exact, sizeof exact, "gate-modbus", "/a"));
  char short_buf[23];
  TEST_ASSERT_FALSE(clu_volume_owner::stash_path(short_buf, sizeof short_buf, "gate-modbus", "/a"));
  TEST_ASSERT_FALSE(clu_volume_owner::stash_path(path, sizeof path, "", "/a"));
  TEST_ASSERT_FALSE(clu_volume_owner::stash_path(path, sizeof path, "clu", nullptr));
  TEST_ASSERT_FALSE(clu_volume_owner::stash_path(nullptr, 8, "clu", "/a"));
}

// First switch: the project goes to the old stash; the new identity has none (core_fs makes an empty /a later).
void test_first_switch_stashes_live()
{
  EntryState st;
  st.live_exists = true;
  expect(entry_actions(st), false, true, false);
}

// Switch back: the live entry goes to its stash, the kept project becomes live again.
void test_switch_back_restores_stash()
{
  EntryState st;
  st.live_exists = true;
  st.new_stash_exists = true;
  expect(entry_actions(st), false, true, true);
}

// An empty live directory is removed, never stashed over nothing; a missing entry of both takes no action.
void test_empty_live_directory_removed()
{
  EntryState st;
  st.live_exists = true;
  st.live_empty_dir = true;
  st.new_stash_exists = true;
  expect(entry_actions(st), true, false, true);
  expect(entry_actions(EntryState{}), false, false, false);
}

// Interrupted after the live entry was stashed: core_fs recreated an empty /a, the old stash exists; the empty one
// goes and the new stash comes in, the old stash is not touched.
void test_interrupted_after_stash()
{
  EntryState st;
  st.live_exists = true;
  st.live_empty_dir = true;
  st.old_stash_exists = true;
  st.new_stash_exists = true;
  expect(entry_actions(st), true, false, true);
}

// Interrupted after the entry was swapped but before the marker: the live entry already is the new identity's and
// the old stash exists; nothing moves (the live one never goes over the old stash).
void test_interrupted_after_swap()
{
  EntryState st;
  st.live_exists = true;
  st.old_stash_exists = true;
  expect(entry_actions(st), false, false, false);
}

} // namespace

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_plan_from_marker);
  RUN_TEST(test_stash_path);
  RUN_TEST(test_first_switch_stashes_live);
  RUN_TEST(test_switch_back_restores_stash);
  RUN_TEST(test_empty_live_directory_removed);
  RUN_TEST(test_interrupted_after_stash);
  RUN_TEST(test_interrupted_after_swap);
  return UNITY_END();
}
