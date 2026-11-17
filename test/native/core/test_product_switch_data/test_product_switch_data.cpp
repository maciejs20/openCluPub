// Tests of openClu's cross-product switch data (src/core/product_switch_product.h, platform/docs/contract.md
// section 19): the data passes the shared check, the own id and the namespaces and paths of espCluBridge and the garage
// display are exactly the agreed ones, and a switch from either erases it.
// Run: .claude/skills/openclu-coding/test.sh core/test_product_switch_data

#include <unity.h>

#include <cstddef>
#include <string_view>

#include "core/product_switch_product.h"
#include "product_switch_decide.h"

static_assert(product_switch::valid_products(product_switch::kOwnId, product_switch::kOthers),
              "openClu's product switch data must pass the shared check");

namespace
{
// openClu's own NVS namespaces (config_store, keys_nvs and its namespace of firmware up to 0.9.x, the boot marker, the
// tfbus copy store): none may be erased.
constexpr std::string_view kPanelNamespaces[] = {"config", "clu_keys", "grenton", "panel_boot", "tfbus"};
} // namespace

// No shared state to reset.
void setUp() {}

// Nothing to clean.
void tearDown() {}

// The own id is "panel" and the other products are espCluBridge and the garage display.
void test_ids()
{
  TEST_ASSERT_EQUAL_STRING("panel", product_switch::kOwnId);
  TEST_ASSERT_EQUAL_size_t(2, std::size(product_switch::kOthers));
  TEST_ASSERT_EQUAL_STRING("espclubridge", product_switch::kOthers[0].id);
  TEST_ASSERT_EQUAL_STRING("garage_display", product_switch::kOthers[1].id);
}

// espCluBridge's namespaces and paths, in the agreed order.
void test_bridge_lists()
{
  const char *const want_ns[] = {"ecb_auth", "ecb_clu", "ecb_hk", "ecb_sec", "ecb_boot", "HAP",
                                 "SRP",      "CHAR",    "WIFI",   "OTA",     "POINT"};
  const product_switch::Product &p = product_switch::kOthers[0];
  TEST_ASSERT_EQUAL_size_t(std::size(want_ns), p.namespaces.size());
  for (std::size_t i = 0; i < std::size(want_ns); ++i)
  {
    TEST_ASSERT_EQUAL_STRING(want_ns[i], p.namespaces[i]);
  }
  TEST_ASSERT_EQUAL_size_t(1, p.paths.size());
  TEST_ASSERT_EQUAL_STRING("/cfg", p.paths[0]);
}

// The garage display's namespaces and path, in the agreed order.
void test_garage_lists()
{
  const char *const want_ns[] = {"gd_cfg", "gd_auth", "gd_boot"};
  const product_switch::Product &p = product_switch::kOthers[1];
  TEST_ASSERT_EQUAL_size_t(std::size(want_ns), p.namespaces.size());
  for (std::size_t i = 0; i < std::size(want_ns); ++i)
  {
    TEST_ASSERT_EQUAL_STRING(want_ns[i], p.namespaces[i]);
  }
  TEST_ASSERT_EQUAL_size_t(1, p.paths.size());
  TEST_ASSERT_EQUAL_STRING("/gd", p.paths[0]);
}

// No namespace of another product is one of openClu's.
void test_no_shared_namespace()
{
  for (const product_switch::Product &other : product_switch::kOthers)
  {
    for (const char *ns : other.namespaces)
    {
      for (const std::string_view own : kPanelNamespaces)
      {
        TEST_ASSERT_FALSE(own == std::string_view(ns));
      }
    }
  }
}

// A stored "garage_display" id erases the garage display's data (second product, mask bit 1).
void test_decision_from_garage()
{
  const product_switch::Decision d = product_switch::decide(product_switch::Stored::Id, "garage_display",
                                                            product_switch::kOwnId, product_switch::kOthers, 0);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(product_switch::Action::Erase),
                          static_cast<std::uint8_t>(d.action));
  TEST_ASSERT_EQUAL_HEX32(0x2, d.erase_mask);
}

// A stored "espclubridge" id erases it; a stored "panel" id keeps everything.
void test_decisions_with_panel_data()
{
  const product_switch::Decision from_bridge = product_switch::decide(
      product_switch::Stored::Id, "espclubridge", product_switch::kOwnId, product_switch::kOthers, 0);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(product_switch::Action::Erase),
                          static_cast<std::uint8_t>(from_bridge.action));
  TEST_ASSERT_EQUAL_HEX32(0x1, from_bridge.erase_mask);
  const product_switch::Decision own = product_switch::decide(product_switch::Stored::Id, "panel",
                                                              product_switch::kOwnId, product_switch::kOthers, 0x1);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(product_switch::Action::Keep),
                          static_cast<std::uint8_t>(own.action));
}

// Runs the tests of this suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_ids);
  RUN_TEST(test_bridge_lists);
  RUN_TEST(test_garage_lists);
  RUN_TEST(test_no_shared_namespace);
  RUN_TEST(test_decision_from_garage);
  RUN_TEST(test_decisions_with_panel_data);
  return UNITY_END();
}
