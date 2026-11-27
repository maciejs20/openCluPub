// Pliki opisowe wobec descriptors.js (configTxt, configJson, diagnosticJson).
// Wygenerowane node z katalogu repozytorium, bez stałych fabrycznych:
//   sn 0x01020304, MAC aa:bb:cc:dd:ee:ff, IP 10.1.0.20, fwVer 5.15.12-2607
//   0 modułów
//   1 moduł: sn 0x01020305, hwType 0x9e, hwVer 1, fwType 0x82, fwApiVer 0x102,
//            fwVer 2.0.2, status DETACHED
//   48 modułów: sn = i+1, hwType 0x1e z bitem 7 na nieparzystych i, hwVer 1,
//               fwType 2, fwApiVer 2, fwVer 2.0.2, ostatni DETACHED
// config.txt jest porównywany bajt w bajt. JSON jest parsowany i zestawiany
// pole po polu (nazwa, kolejność, typ, wartość) – OM nie patrzy na wcięcia.
// Run: bash .claude/skills/openclu-coding/test.sh test_grenton_descriptors
#include <unity.h>

#include "grenton_descriptors.h"

#include "expected_descriptors.inc"

#include <ArduinoJson.h>

#include <cstring>
#include <string_view>

using grenton::proto::CluIdentity;
using grenton::proto::TfbusModule;

namespace
{

// Identity of the CLU used by the generated reference files (no factory values).
CluIdentity identity()
{
  CluIdentity id;
  id.sn = 0x01020304;
  const uint8_t mac[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
  std::memcpy(id.mac, mac, sizeof(mac));
  id.ip = "10.1.0.20";
  id.fw_ver = "5.15.12-2607";
  return id;
}

// The single detached module of the one-module reference files.
TfbusModule one_module()
{
  TfbusModule mod;
  mod.sn = 0x01020305;
  mod.hw_type = 0x9e;
  mod.hw_ver = 1;
  mod.fw_type = 0x82;
  mod.fw_api_ver = 0x102;
  mod.fw_ver = "2.0.2";
  mod.attached = false;
  return mod;
}

// Fills `mods` with the 48 modules of the reference files (bit 7 of hwType on odd i, the last one detached).
void fill_forty_eight(TfbusModule *mods)
{
  for (uint32_t i = 0; i < grenton::proto::kMaxTfBusModules; ++i)
  {
    mods[i].sn = i + 1;
    mods[i].hw_type = static_cast<uint8_t>(0x1e | ((i % 2u) << 7));
    mods[i].hw_ver = 1;
    mods[i].fw_type = 0x02;
    mods[i].fw_api_ver = 0x02;
    mods[i].fw_ver = "2.0.2";
    mods[i].attached = i != 47;
  }
}

// Compares two JSON values field by field (name, order, type, value); fails the test at the first difference.
void assert_json_equal(JsonVariantConst expect, JsonVariantConst got)
{
  if (expect.is<JsonObjectConst>())
  {
    TEST_ASSERT_TRUE(got.is<JsonObjectConst>());
    const JsonObjectConst left = expect.as<JsonObjectConst>();
    const JsonObjectConst right = got.as<JsonObjectConst>();
    auto it_l = left.begin();
    auto it_r = right.begin();
    for (; it_l != left.end() && it_r != right.end(); ++it_l, ++it_r)
    {
      TEST_ASSERT_EQUAL_STRING(it_l->key().c_str(), it_r->key().c_str());
      assert_json_equal(it_l->value(), it_r->value());
    }
    TEST_ASSERT_TRUE(it_l == left.end());
    TEST_ASSERT_TRUE(it_r == right.end());
    return;
  }
  if (expect.is<JsonArrayConst>())
  {
    TEST_ASSERT_TRUE(got.is<JsonArrayConst>());
    const JsonArrayConst left = expect.as<JsonArrayConst>();
    const JsonArrayConst right = got.as<JsonArrayConst>();
    TEST_ASSERT_EQUAL_UINT(left.size(), right.size());
    for (size_t i = 0; i < left.size(); ++i)
    {
      assert_json_equal(left[i], right[i]);
    }
    return;
  }
  if (expect.is<const char *>())
  {
    TEST_ASSERT_TRUE(got.is<const char *>());
    TEST_ASSERT_EQUAL_STRING(expect.as<const char *>(), got.as<const char *>());
    return;
  }
  // Booleans ("cloudConn", "banned" of the diagnostic JSON, P-5) stay booleans.
  if (expect.is<bool>())
  {
    TEST_ASSERT_TRUE(got.is<bool>());
    TEST_ASSERT_EQUAL(expect.as<bool>(), got.as<bool>());
    return;
  }
  if (!expect.is<int64_t>() && expect.is<double>())
  {
    const double left = expect.as<double>();
    const double right = got.as<double>();
    const double delta = left > right ? left - right : right - left;
    TEST_ASSERT_TRUE(delta < 0.00001);
    return;
  }
  TEST_ASSERT_TRUE(expect.is<int64_t>());
  TEST_ASSERT_TRUE(got.is<int64_t>());
  TEST_ASSERT_EQUAL_INT64(expect.as<int64_t>(), got.as<int64_t>());
}

// Writes config.txt for `modules` and compares it byte by byte with `expect`.
void expect_txt(const CluIdentity &id, std::span<const TfbusModule> modules, const char *expect)
{
  uint8_t buf[1024];
  std::memset(buf, 0xa5, sizeof(buf));
  size_t written = 0;
  TEST_ASSERT_TRUE(grenton::proto::write_config_txt(id, modules, buf, written));
  TEST_ASSERT_EQUAL_UINT(std::strlen(expect), written);
  TEST_ASSERT_EQUAL_UINT(grenton::proto::config_txt_bytes(modules.size()), written);
  TEST_ASSERT_EQUAL_MEMORY(expect, buf, written);
  if (written < sizeof(buf))
  {
    TEST_ASSERT_EQUAL_UINT8(0xa5, buf[written]);
  }
}

void expect_docs(const CluIdentity &id, std::span<const TfbusModule> modules, const char *config_js,
                 const char *diagnostic_js)
{
  JsonDocument expect_cfg;
  JsonDocument got_cfg;
  JsonDocument expect_diag;
  JsonDocument got_diag;
  TEST_ASSERT_TRUE(deserializeJson(expect_cfg, config_js) == DeserializationError::Ok);
  TEST_ASSERT_TRUE(deserializeJson(expect_diag, diagnostic_js) == DeserializationError::Ok);
  TEST_ASSERT_TRUE(grenton::proto::write_config_json(id, modules, got_cfg));
  TEST_ASSERT_TRUE(grenton::proto::write_diagnostic_json(id, modules, got_diag));
  assert_json_equal(expect_cfg.as<JsonVariantConst>(), got_cfg.as<JsonVariantConst>());
  assert_json_equal(expect_diag.as<JsonVariantConst>(), got_diag.as<JsonVariantConst>());
}

} // namespace

void setUp() {}
void tearDown() {}

// config.txt for 0, 1 and 48 modules equals the descriptors.js output.
void test_config_txt_zero_one_and_forty_eight()
{
  const CluIdentity id = identity();
  expect_txt(id, {}, kTxt0);
  const TfbusModule one = one_module();
  expect_txt(id, std::span<const TfbusModule>(&one, 1), kTxt1);
  TfbusModule many[grenton::proto::kMaxTfBusModules];
  fill_forty_eight(many);
  expect_txt(id, many, kTxt48);
}

// CONFIG.JSON and the diagnostic JSON equal the descriptors.js output.
void test_json_matches_descriptors_js()
{
  const CluIdentity id = identity();
  expect_docs(id, {}, kCfg0, kDiag0);
  const TfbusModule one = one_module();
  expect_docs(id, std::span<const TfbusModule>(&one, 1), kCfg1, kDiag1);
  TfbusModule many[grenton::proto::kMaxTfBusModules];
  fill_forty_eight(many);
  expect_docs(id, many, kCfg48, kDiag48);
}

// Too many modules or a short buffer: false and the output left untouched.
void test_too_many_modules_and_short_buffer_leave_output()
{
  const CluIdentity id = identity();
  TfbusModule extra[grenton::proto::kMaxTfBusModules + 1];
  fill_forty_eight(extra);
  extra[grenton::proto::kMaxTfBusModules] = extra[0];
  extra[grenton::proto::kMaxTfBusModules].sn = 100;

  uint8_t buf[16];
  std::memset(buf, 0xa5, sizeof(buf));
  size_t written = 77;
  TEST_ASSERT_FALSE(grenton::proto::write_config_txt(id, extra, buf, written));
  TEST_ASSERT_EQUAL_UINT(0, written);
  TEST_ASSERT_EQUAL_UINT8(0xa5, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(0xa5, buf[sizeof(buf) - 1]);

  written = 77;
  std::memset(buf, 0xa5, sizeof(buf));
  TEST_ASSERT_FALSE(grenton::proto::write_config_txt(id, {}, buf, written));
  TEST_ASSERT_EQUAL_UINT(0, written);
  TEST_ASSERT_EQUAL_UINT8(0xa5, buf[0]);

  JsonDocument doc;
  doc["keep"] = 1;
  TEST_ASSERT_FALSE(grenton::proto::write_config_json(id, extra, doc));
  TEST_ASSERT_EQUAL_INT(1, doc["keep"]);
  TEST_ASSERT_FALSE(grenton::proto::write_diagnostic_json(id, extra, doc));
  TEST_ASSERT_EQUAL_INT(1, doc["keep"]);
}

// A module without a supply measurement (SMART_PANEL_FM_4, P-3) reports 0.0 V in the diagnostic JSON; the other
// modules keep the fixed supply voltage.
void test_diagnostic_voltage_without_supply()
{
  const CluIdentity id = identity();
  TfbusModule mods[2];
  mods[0].sn = 1;
  mods[0].hw_type = 0x03;
  mods[0].fw_ver = "6.1.8";
  mods[0].no_supply = true;
  mods[1].sn = 2;
  mods[1].hw_type = 0x1e;
  mods[1].fw_ver = "2.0.2";
  JsonDocument doc;
  TEST_ASSERT_TRUE(grenton::proto::write_diagnostic_json(id, mods, doc));
  TEST_ASSERT_TRUE(doc["tfbusDiagnostic"][0]["voltage"].as<double>() == 0.0);
  TEST_ASSERT_TRUE(doc["tfbusDiagnostic"][1]["voltage"].as<double>() == grenton::proto::kModuleSupplyVoltage);
}

// GATE identity: config.txt starts with 00000001 and carries fwType 1, fwApiVer 0x578, hwType 0x12, hwVer 2 with no
// module line; CONFIG.JSON has the same four numbers and an empty device list.
void test_gate_identity_config_files()
{
  CluIdentity id = identity();
  id.type = grenton::proto::kGateModbusType;
  id.fw_ver = "1.4.1-2334";
  uint8_t buf[grenton::proto::config_txt_bytes(0)] = {};
  size_t written = 0;
  TEST_ASSERT_TRUE(grenton::proto::write_config_txt(id, {}, buf, written));
  const char expected[] = "00000001\r\n01020304\r\naa:bb:cc:dd:ee:ff\r\n00000001\r\n00000578\r\n00000012\r\n"
                          "00000002\r\n";
  TEST_ASSERT_EQUAL_UINT(sizeof expected - 1, written);
  TEST_ASSERT_EQUAL_MEMORY(expected, buf, written);
  JsonDocument doc;
  TEST_ASSERT_TRUE(grenton::proto::write_config_json(id, {}, doc));
  TEST_ASSERT_EQUAL_UINT32(0x12, doc["hwType"].as<uint32_t>());
  TEST_ASSERT_EQUAL_UINT32(2, doc["hwVer"].as<uint32_t>());
  TEST_ASSERT_EQUAL_UINT32(1, doc["fwType"].as<uint32_t>());
  TEST_ASSERT_EQUAL_UINT32(0x578, doc["fwApiVer"].as<uint32_t>());
  TEST_ASSERT_EQUAL_STRING("1.4.1-2334", doc["fwVer"].as<const char *>());
  TEST_ASSERT_EQUAL_UINT(0, doc["tfbusDevices"].as<JsonArrayConst>().size());
}

// GATE ALARM identity: config.txt carries fwType 2 (line 4 exactly 00000002), fwApiVer 0x578, hwType 0x12, hwVer 2.
void test_gate_alarm_identity_config_txt()
{
  CluIdentity id = identity();
  id.type = grenton::proto::kGateAlarmType;
  id.fw_ver = "1.4.2-2346";
  uint8_t buf[grenton::proto::config_txt_bytes(0)] = {};
  size_t written = 0;
  TEST_ASSERT_TRUE(grenton::proto::write_config_txt(id, {}, buf, written));
  const char expected[] = "00000001\r\n01020304\r\naa:bb:cc:dd:ee:ff\r\n00000002\r\n00000578\r\n00000012\r\n"
                          "00000002\r\n";
  TEST_ASSERT_EQUAL_UINT(sizeof expected - 1, written);
  TEST_ASSERT_EQUAL_MEMORY(expected, buf, written);
}

// Type bytes of a config.txt line (also printed by `lsmod` of port 24): bit 7 cleared for a TF-Bus module (OM
// ignores it, F-03), kept for a 1-Wire sensor (`035f8451:ff:28:03`, F-83); the low byte of fwApiVer.
void test_config_line_fields()
{
  TfbusModule tf;
  tf.hw_type = 0x99;
  tf.fw_type = 0x82;
  tf.fw_api_ver = 0x0201;
  const grenton::proto::ConfigLineFields a = grenton::proto::config_line_fields(tf);
  TEST_ASSERT_EQUAL_HEX8(0x19, a.hw_type);
  TEST_ASSERT_EQUAL_HEX8(0x02, a.fw_type);
  TEST_ASSERT_EQUAL_HEX8(0x01, a.fw_api);
  TfbusModule ow;
  ow.hw_type = 0xff;
  ow.fw_type = 0x28;
  ow.fw_api_ver = 0x03;
  ow.one_wire = true;
  const grenton::proto::ConfigLineFields b = grenton::proto::config_line_fields(ow);
  TEST_ASSERT_EQUAL_HEX8(0xff, b.hw_type);
  TEST_ASSERT_EQUAL_HEX8(0x28, b.fw_type);
  TEST_ASSERT_EQUAL_HEX8(0x03, b.fw_api);
}

// Runs the tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_config_txt_zero_one_and_forty_eight);
  RUN_TEST(test_json_matches_descriptors_js);
  RUN_TEST(test_too_many_modules_and_short_buffer_leave_output);
  RUN_TEST(test_config_line_fields);
  RUN_TEST(test_gate_identity_config_files);
  RUN_TEST(test_gate_alarm_identity_config_txt);
  RUN_TEST(test_diagnostic_voltage_without_supply);
  return UNITY_END();
}
