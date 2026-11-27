// Native tests: the TF-Bus code tables of the product link layer (lib/tfbus/tfbus_link tfbus_codes.h) equal the
// espPlatform bus analysis facts (diag_tfbus_analysis tfbus_facts.h), which asks every product with its own link
// layer for this check.
// Run: bash .claude/skills/openclu-coding/test.sh tfbus/test_tfbus_codes_platform

#include <unity.h>

#include <cstddef>

#include "tfbus_codes.h"
#include "tfbus_facts.h"

namespace
{

// Asserts both tables hold the same codes with the same lengths in the same order.
template <class L, class P> void check_equal(const L &link, const P &platform)
{
  TEST_ASSERT_EQUAL(platform.size(), link.size());
  for (std::size_t i = 0; i < link.size(); ++i)
  {
    TEST_ASSERT_EQUAL_HEX8(platform[i].code, link[i].code);
    TEST_ASSERT_EQUAL_UINT8(platform[i].len, link[i].len);
  }
}

} // namespace

// Unity hooks (no shared state).
void setUp() {}
void tearDown() {}

// kKnownList: 22 codes equal to the platform list.
void test_known_list_equals_platform()
{
  check_equal(tfbus::link::kKnownList, diag_tfbus_analysis::tf::kKnownList);
}

// kSmartPanelCodes: 16 codes equal to the platform list.
void test_smartpanel_codes_equal_platform()
{
  check_equal(tfbus::link::kSmartPanelCodes, diag_tfbus_analysis::tf::kSmartPanelCodes);
}

// Runs the table equality tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_known_list_equals_platform);
  RUN_TEST(test_smartpanel_codes_equal_platform);
  return UNITY_END();
}
