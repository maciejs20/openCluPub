// Native tests of grenton_proto cjson_print: the cJSON_Print layout of a:\CONFIG.JSON (create_config_json of CLU
// 5.15.24), of the diagnostic JSON the port 24 `diagnostic_pack` prints (diagnosticPackPrint) and the rewrite
// decision (memcmp over the old size).
// Run: bash .claude/skills/openclu-coding/test.sh test_cjson_print

#include "cjson_print.h"
#include "grenton_descriptors.h"

#include <ArduinoJson.h>
#include <unity.h>

#include <cstring>
#include <span>

namespace
{

// Prints `doc` and checks the text `expected`.
void expect_print(const JsonDocument &doc, const char *expected)
{
  char out[512] = {};
  const std::size_t n = grenton::proto::cjson_print(doc.as<JsonVariantConst>(), out, sizeof out);
  TEST_ASSERT_EQUAL_size_t(std::strlen(expected), n);
  TEST_ASSERT_EQUAL_STRING(expected, out);
}

// Prints the number `d` as the only value of {"v": d} and returns the value text in `out`.
void number_text(double d, char (&out)[64])
{
  JsonDocument doc;
  doc["v"] = d;
  char text[128] = {};
  TEST_ASSERT_TRUE(grenton::proto::cjson_print(doc.as<JsonVariantConst>(), text, sizeof text) > 0);
  const char *start = std::strstr(text, ":\t") + 2;
  const char *end = std::strchr(start, '\n');
  std::memcpy(out, start, static_cast<std::size_t>(end - start));
  out[end - start] = '\0';
}

} // namespace

// Unity hook: nothing to prepare.
void setUp() {}
// Unity hook: nothing to release.
void tearDown() {}

// The CONFIG.JSON shape of the CLU: tab indentation, ":\t" after a key, ",\n" between entries, arrays joined by ", ",
// objects inside an array indented one level deeper, no newline at the end.
void test_config_json_layout()
{
  JsonDocument doc;
  doc["sn"] = 370000846;
  doc["mac"] = "94:3c:c6:7a:8e:b4";
  doc["hwType"] = 35;
  doc["fwVer"] = "1.2.3-2310";
  JsonArray tf = doc["tfbusDevices"].to<JsonArray>();
  JsonObject m = tf.add<JsonObject>();
  m["sn"] = 100000005;
  m["hwType"] = 30;
  tf.add<JsonObject>()["sn"] = 1;
  doc["zwaveDevices"].to<JsonArray>();
  expect_print(doc, "{\n\t\"sn\":\t370000846,\n\t\"mac\":\t\"94:3c:c6:7a:8e:b4\",\n\t\"hwType\":\t35,\n"
                    "\t\"fwVer\":\t\"1.2.3-2310\",\n"
                    "\t\"tfbusDevices\":\t[{\n\t\t\t\"sn\":\t100000005,\n\t\t\t\"hwType\":\t30\n\t\t}, {\n"
                    "\t\t\t\"sn\":\t1\n\t\t}],\n"
                    "\t\"zwaveDevices\":\t[]\n}");
}

// The diagnostic JSON of `diagnostic_pack` (createJsonBody) printed like diagnosticPackPrint: the cJSON_Print layout
// with the module objects one level deeper, the bus voltage as %f and the empty Z-Wave array.
void test_diagnostic_pack_layout()
{
  grenton::proto::CluIdentity id;
  id.sn = 100000002;
  id.ip = "192.168.1.50";
  id.fw_ver = "05.15.24-2635";
  grenton::proto::TfbusModule mod;
  mod.sn = 0x13ab7548;
  mod.hw_type = 0x1e;
  mod.fw_type = 0x02;
  mod.fw_api_ver = 0x02;
  mod.fw_ver = "1.0.0";
  JsonDocument doc;
  TEST_ASSERT_TRUE(grenton::proto::write_diagnostic_json(id, std::span<const grenton::proto::TfbusModule>(&mod, 1),
                                                         doc));
  static char out[1024] = {};
  TEST_ASSERT_TRUE(grenton::proto::cjson_print(doc.as<JsonVariantConst>(), out, sizeof out) > 0);
  TEST_ASSERT_EQUAL_STRING(
      "{\n"
      "\t\"sn\":\t100000002,\n"
      "\t\"status\":\t\"OK\",\n"
      "\t\"ipAddress\":\t\"192.168.1.50\",\n"
      "\t\"cloudConn\":\tfalse,\n"
      "\t\"voltage\":\t24.719000,\n"
      "\t\"hwType\":\t19,\n"
      "\t\"hwVer\":\t1,\n"
      "\t\"fwType\":\t3,\n"
      "\t\"fwApiVer\":\t515,\n"
      "\t\"fwVer\":\t\"05.15.24-2635\",\n"
      "\t\"tfbusDiagnostic\":\t[{\n"
      "\t\t\t\"sn\":\t330003784,\n"
      "\t\t\t\"status\":\t\"OK\",\n"
      "\t\t\t\"voltage\":\t24,\n"
      "\t\t\t\"fails\":\t0,\n"
      "\t\t\t\"banned\":\tfalse,\n"
      "\t\t\t\"hwType\":\t30,\n"
      "\t\t\t\"hwVer\":\t0,\n"
      "\t\t\t\"fwType\":\t2,\n"
      "\t\t\t\"fwApiVer\":\t2,\n"
      "\t\t\t\"fwVer\":\t\"1.0.0\"\n"
      "\t\t}],\n"
      "\t\"zwaveDiagnostic\":\t[]\n"
      "}",
      out);
}

// P-4 / P-5 (createJsonBody, createJsonTfbusDiagnostic): status "LOGGING" while telnet logging is on, "OK" otherwise;
// cloudConn and banned are booleans; fwVer as given (the JSON form "5.15.24-2635").
void test_diagnostic_pack_clu_fields()
{
  grenton::proto::CluIdentity id;
  id.sn = 100000002;
  id.ip = "192.168.1.50";
  id.fw_ver = "5.15.24-2635";
  id.telnet_logging = true;
  grenton::proto::TfbusModule mod;
  mod.sn = 0x13ab7548;
  mod.fw_ver = "1.0.0";
  JsonDocument doc;
  TEST_ASSERT_TRUE(grenton::proto::write_diagnostic_json(id, std::span<const grenton::proto::TfbusModule>(&mod, 1),
                                                         doc));
  static char out[1024] = {};
  TEST_ASSERT_TRUE(grenton::proto::cjson_print(doc.as<JsonVariantConst>(), out, sizeof out) > 0);
  TEST_ASSERT_EQUAL_STRING(
      "{\n"
      "\t\"sn\":\t100000002,\n"
      "\t\"status\":\t\"LOGGING\",\n"
      "\t\"ipAddress\":\t\"192.168.1.50\",\n"
      "\t\"cloudConn\":\tfalse,\n"
      "\t\"voltage\":\t24.719000,\n"
      "\t\"hwType\":\t19,\n"
      "\t\"hwVer\":\t1,\n"
      "\t\"fwType\":\t3,\n"
      "\t\"fwApiVer\":\t515,\n"
      "\t\"fwVer\":\t\"5.15.24-2635\",\n"
      "\t\"tfbusDiagnostic\":\t[{\n"
      "\t\t\t\"sn\":\t330003784,\n"
      "\t\t\t\"status\":\t\"OK\",\n"
      "\t\t\t\"voltage\":\t24,\n"
      "\t\t\t\"fails\":\t0,\n"
      "\t\t\t\"banned\":\tfalse,\n"
      "\t\t\t\"hwType\":\t0,\n"
      "\t\t\t\"hwVer\":\t0,\n"
      "\t\t\t\"fwType\":\t0,\n"
      "\t\t\t\"fwApiVer\":\t0,\n"
      "\t\t\t\"fwVer\":\t\"1.0.0\"\n"
      "\t\t}],\n"
      "\t\"zwaveDiagnostic\":\t[]\n"
      "}",
      out);
  id.telnet_logging = false;
  TEST_ASSERT_TRUE(grenton::proto::write_diagnostic_json(id, std::span<const grenton::proto::TfbusModule>(&mod, 1),
                                                         doc));
  TEST_ASSERT_TRUE(grenton::proto::cjson_print(doc.as<JsonVariantConst>(), out, sizeof out) > 0);
  TEST_ASSERT_EQUAL_STRING(
      "{\n"
      "\t\"sn\":\t100000002,\n"
      "\t\"status\":\t\"OK\",\n"
      "\t\"ipAddress\":\t\"192.168.1.50\",\n"
      "\t\"cloudConn\":\tfalse,\n"
      "\t\"voltage\":\t24.719000,\n"
      "\t\"hwType\":\t19,\n"
      "\t\"hwVer\":\t1,\n"
      "\t\"fwType\":\t3,\n"
      "\t\"fwApiVer\":\t515,\n"
      "\t\"fwVer\":\t\"5.15.24-2635\",\n"
      "\t\"tfbusDiagnostic\":\t[{\n"
      "\t\t\t\"sn\":\t330003784,\n"
      "\t\t\t\"status\":\t\"OK\",\n"
      "\t\t\t\"voltage\":\t24,\n"
      "\t\t\t\"fails\":\t0,\n"
      "\t\t\t\"banned\":\tfalse,\n"
      "\t\t\t\"hwType\":\t0,\n"
      "\t\t\t\"hwVer\":\t0,\n"
      "\t\t\t\"fwType\":\t0,\n"
      "\t\t\t\"fwApiVer\":\t0,\n"
      "\t\t\t\"fwVer\":\t\"1.0.0\"\n"
      "\t\t}],\n"
      "\t\"zwaveDiagnostic\":\t[]\n"
      "}",
      out);
}

// print_number branches: integral within int as %d, a larger integral as %.0f, small or large as %e, else %f.
void test_number_branches()
{
  char out[64] = {};
  number_text(1, out);
  TEST_ASSERT_EQUAL_STRING("1", out);
  number_text(-5, out);
  TEST_ASSERT_EQUAL_STRING("-5", out);
  number_text(4402341740546.0, out);
  TEST_ASSERT_EQUAL_STRING("4402341740546", out);
  number_text(24.46, out);
  TEST_ASSERT_EQUAL_STRING("24.460000", out);
  number_text(0.0000001, out);
  TEST_ASSERT_EQUAL_STRING("1.000000e-07", out);
}

// Text escapes of cJSON and a buffer that is too small.
void test_escapes_and_overflow()
{
  JsonDocument doc;
  doc["t"] = "a\"b\\c\n";
  expect_print(doc, "{\n\t\"t\":\t\"a\\\"b\\\\c\\n\"\n}");
  char small[8] = {};
  TEST_ASSERT_EQUAL_size_t(0, grenton::proto::cjson_print(doc.as<JsonVariantConst>(), small, sizeof small));
}

// create_config_json rewrite rule: empty old file or a difference within the old size rewrites; equal or an old
// text that is a prefix of the new one keeps the file.
void test_needs_rewrite()
{
  using grenton::proto::config_json_needs_rewrite;
  TEST_ASSERT_TRUE(config_json_needs_rewrite("", 0, "{}", 2));
  TEST_ASSERT_FALSE(config_json_needs_rewrite("{}", 2, "{}", 2));
  TEST_ASSERT_TRUE(config_json_needs_rewrite("{a}", 3, "{b}", 3));
  TEST_ASSERT_FALSE(config_json_needs_rewrite("{a", 2, "{a}", 3));
}

// Main Unity runner of the cJSON_Print tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_config_json_layout);
  RUN_TEST(test_diagnostic_pack_layout);
  RUN_TEST(test_diagnostic_pack_clu_fields);
  RUN_TEST(test_number_branches);
  RUN_TEST(test_escapes_and_overflow);
  RUN_TEST(test_needs_rewrite);
  return UNITY_END();
}
