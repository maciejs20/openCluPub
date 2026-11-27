// Unit tests for the GATE ALARM web request checks (lib/clu/clu_bewave_map/src/bewave_request.h): forget kind and
// number ranges at their boundaries, wrong types, and the hub MAC length.
// Run: bash .claude/skills/openclu-coding/test.sh test_bewave_request

#include "bewave_request.h"

#include <unity.h>

#include <string>

using namespace bewave_map;

namespace
{

// check_forget on the JSON text `text`.
RequestCheck forget(const char *text, ForgetRequest &out)
{
  JsonDocument d;
  deserializeJson(d, text);
  return check_forget(d.as<JsonVariantConst>(), out);
}

// check_hub on the JSON text `text`; `mac` gets a copy of the accepted MAC.
RequestCheck hub(const std::string &text, std::string &mac)
{
  JsonDocument d;
  deserializeJson(d, text);
  std::string_view v;
  const RequestCheck r = check_hub(d.as<JsonVariantConst>(), v);
  mac = std::string(v);
  return r;
}

} // namespace

// Nothing to reset.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// Each kind maps to its table.
void test_forget_kinds()
{
  ForgetRequest r;
  TEST_ASSERT_EQUAL(RequestCheck::Ok, forget("{\"kind\":\"zone\",\"nr\":1}", r));
  TEST_ASSERT_EQUAL(ForgetKind::Zone, r.kind);
  TEST_ASSERT_EQUAL(RequestCheck::Ok, forget("{\"kind\":\"scene\",\"nr\":201}", r));
  TEST_ASSERT_EQUAL(ForgetKind::Scene, r.kind);
  TEST_ASSERT_EQUAL(RequestCheck::Ok, forget("{\"kind\":\"device\",\"nr\":12}", r));
  TEST_ASSERT_EQUAL(ForgetKind::Device, r.kind);
  TEST_ASSERT_EQUAL(12, r.nr);
}

// Missing, wrong type or unknown kind is refused as BadKind.
void test_forget_bad_kind()
{
  ForgetRequest r;
  TEST_ASSERT_EQUAL(RequestCheck::BadKind, forget("{\"nr\":1}", r));
  TEST_ASSERT_EQUAL(RequestCheck::BadKind, forget("{\"kind\":1,\"nr\":1}", r));
  TEST_ASSERT_EQUAL(RequestCheck::BadKind, forget("{\"kind\":\"Zone\",\"nr\":1}", r));
  TEST_ASSERT_EQUAL(RequestCheck::BadKind, forget("[]", r));
}

// Zone numbers 1-32: below, at and above both ends.
void test_forget_zone_range()
{
  ForgetRequest r;
  TEST_ASSERT_EQUAL(RequestCheck::BadNr, forget("{\"kind\":\"zone\",\"nr\":0}", r));
  TEST_ASSERT_EQUAL(RequestCheck::Ok, forget("{\"kind\":\"zone\",\"nr\":32}", r));
  TEST_ASSERT_EQUAL(32, r.nr);
  TEST_ASSERT_EQUAL(RequestCheck::BadNr, forget("{\"kind\":\"zone\",\"nr\":33}", r));
}

// Scene numbers 201-256.
void test_forget_scene_range()
{
  ForgetRequest r;
  TEST_ASSERT_EQUAL(RequestCheck::BadNr, forget("{\"kind\":\"scene\",\"nr\":200}", r));
  TEST_ASSERT_EQUAL(RequestCheck::Ok, forget("{\"kind\":\"scene\",\"nr\":256}", r));
  TEST_ASSERT_EQUAL(RequestCheck::BadNr, forget("{\"kind\":\"scene\",\"nr\":257}", r));
}

// Device ids 1-65535 (above the Satel range too).
void test_forget_device_range()
{
  ForgetRequest r;
  TEST_ASSERT_EQUAL(RequestCheck::BadNr, forget("{\"kind\":\"device\",\"nr\":0}", r));
  TEST_ASSERT_EQUAL(RequestCheck::Ok, forget("{\"kind\":\"device\",\"nr\":65535}", r));
  TEST_ASSERT_EQUAL(65535, r.nr);
  TEST_ASSERT_EQUAL(RequestCheck::BadNr, forget("{\"kind\":\"device\",\"nr\":65536}", r));
}

// A missing, fractional or text number is BadNr.
void test_forget_bad_nr_type()
{
  ForgetRequest r;
  TEST_ASSERT_EQUAL(RequestCheck::BadNr, forget("{\"kind\":\"zone\"}", r));
  TEST_ASSERT_EQUAL(RequestCheck::BadNr, forget("{\"kind\":\"zone\",\"nr\":1.5}", r));
  TEST_ASSERT_EQUAL(RequestCheck::BadNr, forget("{\"kind\":\"zone\",\"nr\":\"1\"}", r));
  TEST_ASSERT_EQUAL(RequestCheck::BadNr, forget("{\"kind\":\"zone\",\"nr\":-1}", r));
}

// MAC of 1 and 31 bytes accepted; empty, 32 bytes, missing or not text refused.
void test_hub_mac()
{
  std::string mac;
  TEST_ASSERT_EQUAL(RequestCheck::Ok, hub("{\"mac\":\"A\"}", mac));
  TEST_ASSERT_EQUAL_STRING("A", mac.c_str());
  const std::string m31(31, 'b');
  TEST_ASSERT_EQUAL(RequestCheck::Ok, hub("{\"mac\":\"" + m31 + "\"}", mac));
  TEST_ASSERT_EQUAL_STRING(m31.c_str(), mac.c_str());
  TEST_ASSERT_EQUAL(RequestCheck::BadMac, hub("{\"mac\":\"" + std::string(32, 'b') + "\"}", mac));
  TEST_ASSERT_EQUAL(RequestCheck::BadMac, hub("{\"mac\":\"\"}", mac));
  TEST_ASSERT_EQUAL(RequestCheck::BadMac, hub("{}", mac));
  TEST_ASSERT_EQUAL(RequestCheck::BadMac, hub("{\"mac\":5}", mac));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_forget_kinds);
  RUN_TEST(test_forget_bad_kind);
  RUN_TEST(test_forget_zone_range);
  RUN_TEST(test_forget_scene_range);
  RUN_TEST(test_forget_device_range);
  RUN_TEST(test_forget_bad_nr_type);
  RUN_TEST(test_hub_mac);
  return UNITY_END();
}
