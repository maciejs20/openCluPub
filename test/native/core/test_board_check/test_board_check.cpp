// Native tests of the boot check and the "board" JSON of lib/core/board_spec (board_check.h, board_status.h):
// every check result with its level and env suggestion, no result on an exact match, the feature name list (also the
// KC868-A2v3 with usb_console), the limits JSON, the network uplinks (also of an RMII Ethernet board), the whole board
// object (DevKitC, the KC868-A8 N16R2, the RS485-CAN tfbus class), the firmware class names and the core labels.
// pio test -e native
#include <unity.h>

#include <ArduinoJson.h>

#include <cstdint>
#include <cstring>

#include "board_check.h"
#include "board_status.h"
#include "board_lookup.h"
#include "bsp/boards/esp32s3_devkit/board_spec.h"
#include "bsp/boards/kc868_a2v3/board_spec.h"
#include "bsp/boards/kc868_a8/board_spec.h"
#include "bsp/boards/waveshare_s3_lcd43/board_spec.h"
#include "bsp/boards/waveshare_s3_rs485can/board_spec.h"

using namespace board_model;

namespace
{

// Two variants of one test board: 4 MB with 2 MB PSRAM and 16 MB with 8 MB PSRAM.
Variant g_variants[2];
NetIf g_netifs[1];
BoardSpec g_spec;

// Resets the test board: ESP32-S3, the two variants, Wi-Fi.
void reset_spec()
{
  g_variants[0] = Variant{ "n4", 4u << 20, 2u << 20, PsramType::Quad, false, 0, 0, 0, 0, Firmware::Full };
  g_variants[1] = Variant{ "n16r8", 16u << 20, 8u << 20, PsramType::Octal, true, 0, 0, 0, 0, Firmware::Full };
  g_netifs[0] = NetIf{ NetKind::WifiNative };
  g_spec = BoardSpec{};
  g_spec.id = "test-board";
  g_spec.title = "Test";
  g_spec.chip = Chip::Esp32S3;
  g_spec.variants = g_variants;
  g_spec.variant_count = 2;
  g_spec.netifs = g_netifs;
  g_spec.netif_count = 1;
  g_spec.features.wifi = true;
}

// Facts of a chip that exactly matches variant `v`; the partitions end at the last byte of its flash.
BootFacts exact(const Variant &v)
{
  BootFacts f;
  f.chip = Chip::Esp32S3;
  f.flash_physical = v.flash_bytes;
  f.flash_header = v.flash_bytes;
  f.partition_end = v.flash_bytes;
  f.psram_found = v.psram_bytes;
  return f;
}

// Asserts that `report` holds exactly one result `id` with `level` and the suggested variant `suggest`.
void assert_single(const CheckReport &report, CheckId id, CheckLevel level, const Variant *suggest)
{
  TEST_ASSERT_EQUAL_UINT8(1, report.count);
  TEST_ASSERT_EQUAL(static_cast<int>(id), static_cast<int>(report.results[0].id));
  TEST_ASSERT_EQUAL(static_cast<int>(level), static_cast<int>(report.results[0].level));
  TEST_ASSERT_EQUAL_PTR(suggest, report.results[0].suggest);
}

} // namespace

// Unity hook: every test starts from the test board.
void setUp()
{
  reset_spec();
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// An exact match gives no result at all, on both variants and on both real boards.
void test_exact_match_has_no_result()
{
  TEST_ASSERT_EQUAL_UINT8(0, check_board(g_spec, g_variants[0], exact(g_variants[0])).count);
  TEST_ASSERT_EQUAL_UINT8(0, check_board(g_spec, g_variants[1], exact(g_variants[1])).count);
  const BoardSpec &ws = board_spec::waveshare_s3_lcd43::kSpec;
  TEST_ASSERT_EQUAL_UINT8(0, check_board(ws, ws.variants[0], exact(ws.variants[0])).count);
  const BoardSpec &dk = board_spec::esp32s3_devkit::kSpec;
  TEST_ASSERT_EQUAL_UINT8(0, check_board(dk, dk.variants[0], exact(dk.variants[0])).count);
  TEST_ASSERT_FALSE(check_board(g_spec, g_variants[1], exact(g_variants[1])).has_error());
}

// Partitions ending below the flash are not a result either.
void test_partitions_below_flash_no_result()
{
  BootFacts f = exact(g_variants[1]);
  f.partition_end = 0x800000;
  TEST_ASSERT_EQUAL_UINT8(0, check_board(g_spec, g_variants[1], f).count);
}

// Another chip family: error, no suggestion (a different board).
void test_chip_mismatch()
{
  BootFacts f = exact(g_variants[1]);
  f.chip = Chip::Esp32;
  const CheckReport r = check_board(g_spec, g_variants[1], f);
  assert_single(r, CheckId::ChipMismatch, CheckLevel::Error, nullptr);
  TEST_ASSERT_TRUE(r.has_error());
}

// A 16 MB image on a 4 MB chip: flash smaller (error) and partitions beyond the flash (error), both
// suggesting the 4 MB variant.
void test_flash_smaller_than_variant()
{
  BootFacts f = exact(g_variants[1]);
  f.flash_physical = 4u << 20;
  f.psram_found = 2u << 20;
  const CheckReport r = check_board(g_spec, g_variants[1], f);
  TEST_ASSERT_EQUAL_UINT8(2, r.count);
  TEST_ASSERT_EQUAL(static_cast<int>(CheckId::FlashSmallerThanVariant), static_cast<int>(r.results[0].id));
  TEST_ASSERT_EQUAL(static_cast<int>(CheckLevel::Error), static_cast<int>(r.results[0].level));
  TEST_ASSERT_EQUAL_PTR(&g_variants[0], r.results[0].suggest);
  TEST_ASSERT_EQUAL(static_cast<int>(CheckId::PartitionBeyondFlash), static_cast<int>(r.results[1].id));
  TEST_ASSERT_EQUAL(static_cast<int>(CheckLevel::Error), static_cast<int>(r.results[1].level));
  TEST_ASSERT_EQUAL_PTR(&g_variants[0], r.results[1].suggest);
}

// A 4 MB image on a 16 MB chip: flash larger (warning only), suggesting n16r8.
void test_flash_larger()
{
  const CheckReport r = check_board(g_spec, g_variants[0], exact(g_variants[1]));
  assert_single(r, CheckId::FlashLargerThanVariant, CheckLevel::Warn, &g_variants[1]);
  TEST_ASSERT_FALSE(r.has_error());
}

// No PSRAM found on a variant with PSRAM, flash equal: error (no project can run); with any PSRAM found nothing.
void test_psram_missing()
{
  BootFacts f = exact(g_variants[1]);
  f.psram_found = 0;
  const CheckReport r = check_board(g_spec, g_variants[1], f);
  TEST_ASSERT_EQUAL_UINT8(1, r.count);
  TEST_ASSERT_EQUAL(static_cast<int>(CheckId::PsramMissing), static_cast<int>(r.results[0].id));
  TEST_ASSERT_EQUAL(static_cast<int>(CheckLevel::Error), static_cast<int>(r.results[0].level));
  TEST_ASSERT_TRUE(r.has_error());
  f.psram_found = 2u << 20;
  TEST_ASSERT_EQUAL_UINT8(0, check_board(g_spec, g_variants[1], f).count);
}

// The image header allows less flash than the partition table needs: partitions beyond the flash, one byte over
// the limit is enough; exactly at the limit is fine.
void test_partition_beyond_header_flash()
{
  BootFacts f = exact(g_variants[1]);
  f.flash_header = 8u << 20;
  f.partition_end = (8u << 20) + 1;
  assert_single(check_board(g_spec, g_variants[1], f), CheckId::PartitionBeyondFlash, CheckLevel::Error, nullptr);
  f.partition_end = 8u << 20;
  TEST_ASSERT_EQUAL_UINT8(0, check_board(g_spec, g_variants[1], f).count);
}

// usable_flash takes the smaller known size; partition_fits checks the end against it without wrapping.
void test_usable_flash_and_partition_fits()
{
  BootFacts f;
  f.flash_physical = 16u << 20;
  f.flash_header = 4u << 20;
  TEST_ASSERT_EQUAL_UINT32(4u << 20, usable_flash(f));
  f.flash_header = 0;
  TEST_ASSERT_EQUAL_UINT32(16u << 20, usable_flash(f));
  TEST_ASSERT_TRUE(partition_fits(0x3F0000, 0x10000, 4u << 20));
  TEST_ASSERT_FALSE(partition_fits(0x3F0000, 0x10001, 4u << 20));
  TEST_ASSERT_FALSE(partition_fits(0xFFFFF000u, 0x2000, 4u << 20));
}

// matching_variant needs both the flash size and the PSRAM presence.
void test_matching_variant()
{
  TEST_ASSERT_EQUAL_PTR(&g_variants[0], matching_variant(g_spec, 4u << 20, 2u << 20));
  TEST_ASSERT_NULL(matching_variant(g_spec, 4u << 20, 0));
  TEST_ASSERT_EQUAL_PTR(&g_variants[1], matching_variant(g_spec, 16u << 20, 8u << 20));
  TEST_ASSERT_NULL(matching_variant(g_spec, 16u << 20, 0));
  TEST_ASSERT_NULL(matching_variant(g_spec, 8u << 20, 8u << 20));
}

// Result, level and chip names of the API; env name of board and variant, refused when it does not fit.
void test_names_and_env()
{
  TEST_ASSERT_EQUAL_STRING("chip_mismatch", check_id_name(CheckId::ChipMismatch));
  TEST_ASSERT_EQUAL_STRING("flash_smaller_than_variant", check_id_name(CheckId::FlashSmallerThanVariant));
  TEST_ASSERT_EQUAL_STRING("flash_larger_than_variant", check_id_name(CheckId::FlashLargerThanVariant));
  TEST_ASSERT_EQUAL_STRING("partition_beyond_flash", check_id_name(CheckId::PartitionBeyondFlash));
  TEST_ASSERT_EQUAL_STRING("psram_missing", check_id_name(CheckId::PsramMissing));
  TEST_ASSERT_EQUAL_STRING("info", check_level_name(CheckLevel::Info));
  TEST_ASSERT_EQUAL_STRING("warn", check_level_name(CheckLevel::Warn));
  TEST_ASSERT_EQUAL_STRING("error", check_level_name(CheckLevel::Error));
  TEST_ASSERT_EQUAL_STRING("esp32", chip_name(Chip::Esp32));
  TEST_ASSERT_EQUAL_STRING("esp32s3", chip_name(Chip::Esp32S3));
  TEST_ASSERT_EQUAL_STRING("esp32p4", chip_name(Chip::Esp32P4));
  char env[25];
  TEST_ASSERT_TRUE(format_env("waveshare-s3-lcd43", "n16r8", env, sizeof env));
  TEST_ASSERT_EQUAL_STRING("waveshare-s3-lcd43-n16r8", env);
  char small[24];
  TEST_ASSERT_FALSE(format_env("waveshare-s3-lcd43", "n16r8", small, sizeof small));
  TEST_ASSERT_EQUAL_STRING("", small);
}

// Feature names: the true fields in declaration order (devkit: no display group; Waveshare: all but ethernet; both
// end with lua, psram, the class facts clu and mqtt, ws_push and notify).
void test_feature_names()
{
  const char *names[kFeatureCount];
  const size_t dk = feature_names(board_spec::esp32s3_devkit::kSpec.features, names, kFeatureCount);
  TEST_ASSERT_EQUAL_size_t(13, dk);
  const char *expected_dk[] = { "wifi", "mqtt_tls", "onewire", "rs485", "modbus", "i2c_expander", "adc_value",
                                "lua", "psram", "clu", "mqtt", "ws_push", "notify" };
  for (size_t i = 0; i < 13; ++i)
  {
    TEST_ASSERT_EQUAL_STRING(expected_dk[i], names[i]);
  }
  const size_t ws = feature_names(board_spec::waveshare_s3_lcd43::kSpec.features, names, kFeatureCount);
  TEST_ASSERT_EQUAL_size_t(19, ws);
  TEST_ASSERT_EQUAL_STRING("display", names[0]);
  TEST_ASSERT_EQUAL_STRING("backlight_channel", names[5]);
  TEST_ASSERT_EQUAL_STRING("wifi", names[6]);
  TEST_ASSERT_EQUAL_STRING("mqtt_tls", names[7]);
  TEST_ASSERT_EQUAL_STRING("adc_value", names[12]);
  TEST_ASSERT_EQUAL_STRING("lua", names[13]);
  TEST_ASSERT_EQUAL_STRING("psram", names[14]);
  TEST_ASSERT_EQUAL_STRING("clu", names[15]);
  TEST_ASSERT_EQUAL_STRING("mqtt", names[16]);
  TEST_ASSERT_EQUAL_STRING("ws_push", names[17]);
  TEST_ASSERT_EQUAL_STRING("notify", names[18]);
  // A smaller output keeps the first names only.
  TEST_ASSERT_EQUAL_size_t(2, feature_names(board_spec::waveshare_s3_lcd43::kSpec.features, names, 2));
}

// Feature names: gate_alarm is named "gate_alarm" and comes after ws_push.
void test_feature_name_gate_alarm()
{
  Features f{};
  f.ws_push = true;
  f.gate_alarm = true;
  const char *names[kFeatureCount];
  TEST_ASSERT_EQUAL_size_t(2, feature_names(f, names, kFeatureCount));
  TEST_ASSERT_EQUAL_STRING("ws_push", names[0]);
  TEST_ASSERT_EQUAL_STRING("gate_alarm", names[1]);
}

// Feature names of the KC868-A2v3 (Z-792): no display group and no Wi-Fi, ends with the class facts, usb_console
// (the log console on the native USB port), oled_service (Z-793), ws_push and notify (the last Features field).
void test_feature_names_usb_console()
{
  const char *names[kFeatureCount];
  const size_t n = feature_names(board_spec::kc868_a2v3::kSpec.features, names, kFeatureCount);
  const char *expected[] = { "ethernet", "mqtt_tls", "onewire", "rs485", "modbus", "i2c_expander", "adc_value",
                             "lua", "psram", "rtc", "eth_spi", "clu", "mqtt", "usb_console",
                             "oled_service", "ws_push", "notify" };
  TEST_ASSERT_EQUAL_size_t(sizeof expected / sizeof expected[0], n);
  for (size_t i = 0; i < n; ++i)
  {
    TEST_ASSERT_EQUAL_STRING(expected[i], names[i]);
  }
}

// Feature names of a static-engine board without PSRAM: neither lua nor psram is listed.
void test_feature_names_without_lua_and_psram()
{
  Features f{};
  f.wifi = true;
  f.ethernet = true;
  const char *names[kFeatureCount];
  TEST_ASSERT_EQUAL_size_t(2, feature_names(f, names, kFeatureCount));
  TEST_ASSERT_EQUAL_STRING("wifi", names[0]);
  TEST_ASSERT_EQUAL_STRING("ethernet", names[1]);
  f.lua = true;
  TEST_ASSERT_EQUAL_size_t(3, feature_names(f, names, kFeatureCount));
  TEST_ASSERT_EQUAL_STRING("lua", names[2]);
}

// Limits JSON: max from the spec (bus limits from bus_max), used from the usage, peak only for three limits.
void test_limits_json()
{
  BoardUsage u;
  u.modules = 3;
  u.sensors = 2;
  u.object_slots = 120;
  u.object_slots_peak = 130;
  u.lua_heap = 5000;
  u.lua_heap_peak = 9000;
  u.coroutines = 4;
  u.coroutines_peak = 7;
  u.mqtt_channels = 5;
  u.devices_json = 777;
  JsonDocument doc;
  fill_limits(doc.to<JsonObject>(), board_spec::esp32s3_devkit::kSpec, u);
  char out[1024];
  serializeJson(doc, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING(
      "{\"modules\":{\"max\":48,\"used\":3},\"sensors\":{\"max\":160,\"used\":2},"
      "\"object_slots\":{\"max\":400,\"used\":120,\"peak\":130},"
      "\"lua_heap\":{\"max\":2097152,\"used\":5000,\"peak\":9000},"
      "\"coroutines\":{\"max\":256,\"used\":4,\"peak\":7},\"mqtt_channels\":{\"max\":16,\"used\":5},"
      "\"modbus_channels\":{\"max\":32,\"used\":0},\"uart\":{\"max\":2,\"used\":0},"
      "\"onewire\":{\"max\":4,\"used\":0},\"i2c\":{\"max\":2,\"used\":0},"
      "\"devices_json\":{\"max\":65536,\"used\":777}}",
      out);
}

// A class without the modbus feature (build_class without the experimental switch, Z-991) reports the Modbus channel
// limit as 0; the other limits stay.
void test_limits_json_without_modbus_feature()
{
  const BoardDef &def = board_spec::esp32s3_devkit::kBoard;
  const BoardSpec pub = resolve(def, build_class(def.classes[class_index(def, Firmware::Full)], false));
  BoardUsage u;
  JsonDocument doc;
  fill_limits(doc.to<JsonObject>(), pub, u);
  TEST_ASSERT_EQUAL_UINT32(0, doc["modbus_channels"]["max"].as<uint32_t>());
  TEST_ASSERT_EQUAL_UINT32(16, doc["mqtt_channels"]["max"].as<uint32_t>());
}

// The whole board object of the devkit with one check result (flash larger, suggesting nothing on a one-variant
// board whose variant does not match).
void test_board_json_devkit()
{
  const BoardSpec &dk = board_spec::esp32s3_devkit::kSpec;
  CheckReport report;
  report.results[0] = CheckResult{ CheckId::FlashLargerThanVariant, CheckLevel::Warn, nullptr };
  report.count = 1;
  BoardRuntime rt;
  rt.env = "esp32s3-devkit-n16r8";
  rt.flash_chip = 32u << 20;
  rt.psram_found = 8u << 20;
  rt.checks = &report;
  JsonDocument doc;
  fill_board(doc.to<JsonObject>(), dk, dk.variants[0], rt);
  doc.remove("limits");
  char out[1024];
  serializeJson(doc, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING(
      "{\"id\":\"esp32s3-devkit\",\"title\":\"ESP32-S3 DevKitC-1 (N16R8)\",\"variant\":\"n16r8\","
      "\"firmware\":\"full\",\"chip\":\"esp32s3\","
      "\"env\":\"esp32s3-devkit-n16r8\",\"flash\":{\"build\":16777216,\"chip\":33554432},"
      "\"psram\":{\"build\":8388608,\"found\":8388608},\"ota\":true,\"fs_bytes\":6160384,"
      "\"features\":[\"wifi\",\"mqtt_tls\",\"onewire\",\"rs485\",\"modbus\",\"i2c_expander\",\"adc_value\","
      "\"lua\",\"psram\",\"clu\",\"mqtt\",\"ws_push\",\"notify\",\"mqtt_channels\"],"
      "\"identities\":[\"clu\",\"gate-modbus\"],\"cpu_clocks\":[\"80\",\"160\",\"240\",\"auto\"],"
      "\"module_set\":{\"fixed\":false,\"locked\":false,\"open\":false},"
      "\"fixed_outputs\":\"none\",\"net\":{\"uplinks\":[\"wifi\"],"
      "\"ap_modes\":[\"fallback\",\"off\"]},\"devices\":[],"
      "\"checks\":[{\"id\":\"flash_larger_than_variant\",\"level\":\"warn\",\"suggest_env\":null}]}",
      out);
}

// A board without the modbus feature offers only the CLU identity.
void test_board_identities_without_modbus()
{
  BoardSpec spec = board_spec::esp32s3_devkit::kSpec;
  spec.features.modbus = false;
  BoardRuntime rt;
  JsonDocument doc;
  fill_board(doc.to<JsonObject>(), spec, spec.variants[0], rt);
  char out[64];
  serializeJson(doc["identities"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("[\"clu\"]", out);
}

// The gatealarm class of the DevKitC-1 offers only the "gate-alarm" identity.
void test_board_identities_gatealarm()
{
  namespace dk = board_spec::esp32s3_devkit;
  const BoardSpec spec = resolve(dk::kBoard, dk::kBoard.classes[class_index(dk::kBoard, Firmware::GateAlarm)]);
  BoardRuntime rt;
  JsonDocument doc;
  fill_board(doc.to<JsonObject>(), spec, dk::kVariant_n16r8_gatealarm, rt);
  char out[64];
  serializeJson(doc["identities"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("[\"gate-alarm\"]", out);
}

// "cpu_clocks": "auto" only on a board that lowers the CPU clock in that mode (Z-1014).
void test_board_cpu_clocks()
{
  BoardSpec spec = board_spec::esp32s3_devkit::kSpec;
  BoardRuntime rt;
  JsonDocument doc;
  char out[64];
  fill_board(doc.to<JsonObject>(), spec, spec.variants[0], rt);
  serializeJson(doc["cpu_clocks"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("[\"80\",\"160\",\"240\",\"auto\"]", out);
  spec.cpu_auto_clock = false;
  doc.clear();
  fill_board(doc.to<JsonObject>(), spec, spec.variants[0], rt);
  serializeJson(doc["cpu_clocks"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("[\"80\",\"160\",\"240\"]", out);
}

// "module_set" from the spec: a set without the lock is fixed only, a lock flag without modules is nothing.
void test_board_module_set_flags()
{
  BoardSpec spec = board_spec::kc868_a8::kSpec;
  spec.module_set.locked = false;
  spec.module_set.open = false; // the flag pair under test, independent of the board's open set (Z-1010)
  BoardRuntime rt;
  JsonDocument doc;
  fill_board(doc.to<JsonObject>(), spec, spec.variants[0], rt);
  char out[64];
  serializeJson(doc["module_set"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("{\"fixed\":true,\"locked\":false,\"open\":false}", out);
  spec.module_set.count = 0;
  spec.module_set.locked = true;
  JsonDocument none;
  fill_board(none.to<JsonObject>(), spec, spec.variants[0], rt);
  serializeJson(none["module_set"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("{\"fixed\":false,\"locked\":false,\"open\":false}", out);
}

// "fixed_outputs" from the board spec (op. 2026-11-29): "relay" on the KC868-A8 and KC868-A2v3, "transistor" for a
// transistor board, "none" on the DevKitC; output_kind_name() gives "" for a value outside OutputKind.
void test_board_fixed_outputs()
{
  BoardRuntime rt;
  const char *const kWant[] = { "relay", "relay", "transistor", "none" };
  BoardSpec specs[] = { board_spec::kc868_a8::kSpec, board_spec::kc868_a2v3::kSpec, board_spec::kc868_a8::kSpec,
                        board_spec::esp32s3_devkit::kSpec };
  specs[2].fixed_outputs = OutputKind::Transistor;
  for (uint8_t i = 0; i < 4; ++i)
  {
    JsonDocument doc;
    fill_board(doc.to<JsonObject>(), specs[i], specs[i].variants[0], rt);
    TEST_ASSERT_EQUAL_STRING(kWant[i], doc["fixed_outputs"].as<const char *>());
  }
  TEST_ASSERT_EQUAL_STRING("", output_kind_name(static_cast<OutputKind>(7)));
}

// "module_set.open" (Z-794): an open fixed set reports it, an open flag without modules is nothing.
void test_board_module_set_open()
{
  BoardSpec spec = board_spec::kc868_a8::kSpec;
  spec.module_set.locked = false;
  spec.module_set.open = true;
  BoardRuntime rt;
  JsonDocument doc;
  fill_board(doc.to<JsonObject>(), spec, spec.variants[0], rt);
  char out[64];
  serializeJson(doc["module_set"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("{\"fixed\":true,\"locked\":false,\"open\":true}", out);
  spec.module_set.count = 0;
  JsonDocument none;
  fill_board(none.to<JsonObject>(), spec, spec.variants[0], rt);
  serializeJson(none["module_set"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("{\"fixed\":false,\"locked\":false,\"open\":false}", out);
}

// Network choices: a Wi-Fi board offers wifi with fallback/off (also with an Ethernet interface while the feature
// `ethernet` is off); an Ethernet board eth with service, Wi-Fi not offered.
void test_net_offer()
{
  NetOffer o = net_offer(g_spec);
  TEST_ASSERT_FALSE(o.eth);
  TEST_ASSERT_TRUE(o.wifi);
  TEST_ASSERT_TRUE(o.ap_fallback);
  TEST_ASSERT_FALSE(o.ap_service);
  TEST_ASSERT_TRUE(o.ap_off);
  g_netifs[0] = NetIf{ NetKind::EthSpiW5500 };
  // An Ethernet interface with the feature off leaves a Wi-Fi board (a board whose Ethernet driver is not there yet).
  g_spec.features.ethernet = false;
  o = net_offer(g_spec);
  TEST_ASSERT_FALSE(o.eth);
  TEST_ASSERT_TRUE(o.wifi);
  TEST_ASSERT_TRUE(o.ap_fallback);
  TEST_ASSERT_TRUE(o.ap_off);
  g_spec.features.ethernet = true;
  o = net_offer(g_spec);
  TEST_ASSERT_TRUE(o.eth);
  TEST_ASSERT_FALSE(o.wifi);
  TEST_ASSERT_FALSE(o.ap_fallback);
  TEST_ASSERT_TRUE(o.ap_service);
  TEST_ASSERT_FALSE(o.ap_off);
}

// Network choices without the feature `wifi`: an Ethernet board keeps "eth" and "service"; a board with neither link
// offers no uplink and only "off".
void test_net_offer_without_wifi()
{
  g_spec.features.wifi = false;
  NetOffer o = net_offer(g_spec);
  TEST_ASSERT_FALSE(o.eth);
  TEST_ASSERT_FALSE(o.wifi);
  TEST_ASSERT_FALSE(o.ap_fallback);
  TEST_ASSERT_FALSE(o.ap_service);
  TEST_ASSERT_TRUE(o.ap_off);
  g_netifs[0] = NetIf{ NetKind::EthSpiW5500 };
  g_spec.features.ethernet = true;
  o = net_offer(g_spec);
  TEST_ASSERT_TRUE(o.eth);
  TEST_ASSERT_FALSE(o.wifi);
  TEST_ASSERT_FALSE(o.ap_fallback);
  TEST_ASSERT_TRUE(o.ap_service);
  TEST_ASSERT_FALSE(o.ap_off);
}

// A suggestion becomes "<board>-<variant>"; an Ethernet board has the uplink "eth" and the AP mode "service";
// a spec device is listed with state "no_driver".
void test_board_json_suggestion_eth_device()
{
  g_netifs[0] = NetIf{ NetKind::EthSpiW5500 };
  g_spec.features.ethernet = true;
  BoardDevice dev{ "in1", "Wejścia", DeviceKind::Pcf8574, 0x22, true, true, 0xFF, "IN", 8 };
  g_spec.devices = &dev;
  g_spec.device_count = 1;
  CheckReport report;
  report.results[0] = CheckResult{ CheckId::FlashSmallerThanVariant, CheckLevel::Error, &g_variants[0] };
  report.count = 1;
  BoardRuntime rt;
  rt.checks = &report;
  JsonDocument doc;
  fill_board(doc.to<JsonObject>(), g_spec, g_variants[1], rt);
  TEST_ASSERT_EQUAL_STRING("test-board-n4", doc["checks"][0]["suggest_env"].as<const char *>());
  TEST_ASSERT_EQUAL_STRING("eth", doc["net"]["uplinks"][0].as<const char *>());
  TEST_ASSERT_EQUAL_size_t(1, doc["net"]["uplinks"].size());
  TEST_ASSERT_EQUAL_STRING("service", doc["net"]["ap_modes"][0].as<const char *>());
  TEST_ASSERT_EQUAL_size_t(1, doc["net"]["ap_modes"].size());
  TEST_ASSERT_EQUAL_STRING("in1", doc["devices"][0]["id"].as<const char *>());
  TEST_ASSERT_EQUAL_STRING("no_driver", doc["devices"][0]["state"].as<const char *>());
}

// A device state from the expander plugin replaces "no_driver"; a nullptr entry keeps it.
void test_board_json_device_state()
{
  BoardDevice devs[2] = {{ "din", "Wejścia", DeviceKind::Pcf8574, 0x22, true, true, 16, "di", 8 },
                         { "rel", "Przekaźniki", DeviceKind::Pcf8574, 0x24, false, true, 0xFF, "k", 8 }};
  g_spec.devices = devs;
  g_spec.device_count = 2;
  const char *states[2] = { "no_ack", nullptr };
  BoardRuntime rt;
  rt.device_states = states;
  JsonDocument doc;
  fill_board(doc.to<JsonObject>(), g_spec, g_variants[0], rt);
  TEST_ASSERT_EQUAL_STRING("no_ack", doc["devices"][0]["state"].as<const char *>());
  TEST_ASSERT_EQUAL_STRING("no_driver", doc["devices"][1]["state"].as<const char *>());
  g_spec.devices = nullptr;
  g_spec.device_count = 0;
}

// Core labels of the task layout.
void test_core_labels()
{
  TEST_ASSERT_EQUAL_STRING("Rdzeń 0 – sieć", core_label(0, true));
  TEST_ASSERT_EQUAL_STRING("Rdzeń 0 – sieć", core_label(0, false));
  TEST_ASSERT_EQUAL_STRING("Rdzeń 1 – ekran", core_label(1, true));
  TEST_ASSERT_EQUAL_STRING("Rdzeń 1 – CLU", core_label(1, false));
  TEST_ASSERT_EQUAL_STRING("", core_label(2, false));
}

// OTA chip check: same chip passes, another chip is refused with the name of the build chip.
void test_image_chip_refusal()
{
  TEST_ASSERT_NULL(board_model::image_chip_refusal(0, 0));
  TEST_ASSERT_NULL(board_model::image_chip_refusal(9, 9));
  TEST_ASSERT_EQUAL_STRING("obraz dla innego układu niż ESP32", board_model::image_chip_refusal(9, 0));
  TEST_ASSERT_EQUAL_STRING("obraz dla innego układu niż ESP32-S3", board_model::image_chip_refusal(0, 9));
  TEST_ASSERT_EQUAL_STRING("obraz dla innego układu niż ESP32-P4", board_model::image_chip_refusal(9, 18));
  TEST_ASSERT_EQUAL_STRING("obraz dla innego układu niż oczekiwany", board_model::image_chip_refusal(9, 5));
}

// KC868-A8 N16R2: a plain ESP32 with 16 MB flash and the 2 MB PSRAM of the variant gives no result; the same chip
// without PSRAM found (a stock 4 MB module, or U17 still driving the PSRAM chip select) gives psram_missing.
void test_kc868_exact_match_and_psram_missing()
{
  const BoardSpec &kc = board_spec::kc868_a8::kSpec;
  BootFacts f = exact(board_spec::kc868_a8::kVariant_n16r2);
  f.chip = Chip::Esp32;
  TEST_ASSERT_EQUAL_UINT8(0, check_board(kc, board_spec::kc868_a8::kVariant_n16r2, f).count);
  f.psram_found = 0;
  const CheckReport r = check_board(kc, board_spec::kc868_a8::kVariant_n16r2, f);
  TEST_ASSERT_EQUAL_UINT8(1, r.count);
  TEST_ASSERT_EQUAL(static_cast<int>(CheckId::PsramMissing), static_cast<int>(r.results[0].id));
}

// An RMII interface counts as Ethernet like a W5500 one: "eth" with "service" while the feature is on, a Wi-Fi board
// while it is off.
void test_net_offer_rmii()
{
  g_netifs[0] = NetIf{ NetKind::EthRmii, EthPhy::Lan8720, 0, -1, EthClock::Gpio17Out };
  NetOffer o = net_offer(g_spec);
  TEST_ASSERT_FALSE(o.eth);
  TEST_ASSERT_TRUE(o.wifi);
  g_spec.features.ethernet = true;
  o = net_offer(g_spec);
  TEST_ASSERT_TRUE(o.eth);
  TEST_ASSERT_FALSE(o.wifi);
  TEST_ASSERT_TRUE(o.ap_service);
  TEST_ASSERT_FALSE(o.ap_fallback);
  TEST_ASSERT_FALSE(o.ap_off);
}

// Board object of the KC868-A8 N16R2: ESP32, 16 MB flash and 2 MB PSRAM, OTA, the full class with the features
// ethernet, mqtt_tls, onewire, i2c_expander, lua, psram, clu, mqtt, ws_push and notify, only the CLU identity (no
// Modbus), uplink "eth" with AP mode "service", its two PCF8574 devices and no check result.
void test_board_json_kc868()
{
  const BoardSpec &kc = board_spec::kc868_a8::kSpec;
  CheckReport report;
  BoardRuntime rt;
  rt.env = "kc868a8-n16r2";
  rt.flash_chip = 16u << 20;
  rt.psram_found = 2u << 20;
  rt.checks = &report;
  JsonDocument doc;
  fill_board(doc.to<JsonObject>(), kc, board_spec::kc868_a8::kVariant_n16r2, rt);
  doc.remove("limits");
  TEST_ASSERT_EQUAL_size_t(2, doc["devices"].size());
  TEST_ASSERT_EQUAL_STRING("din", doc["devices"][0]["id"].as<const char *>());
  TEST_ASSERT_EQUAL_STRING("rel", doc["devices"][1]["id"].as<const char *>());
  doc.remove("devices");
  char out[1024];
  serializeJson(doc, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING(
      "{\"id\":\"kc868-a8\",\"title\":\"Kincony KC868-A8\",\"variant\":\"n16r2\",\"firmware\":\"full\","
      "\"chip\":\"esp32\",\"env\":\"kc868a8-n16r2\",\"flash\":{\"build\":16777216,\"chip\":16777216},"
      "\"psram\":{\"build\":2097152,\"found\":2097152},\"ota\":true,\"fs_bytes\":6160384,"
      "\"features\":[\"ethernet\",\"mqtt_tls\",\"onewire\",\"i2c_expander\",\"lua\",\"psram\",\"clu\",\"mqtt\","
      "\"ws_push\",\"notify\",\"mqtt_channels\"],"
      "\"identities\":[\"clu\"],\"cpu_clocks\":[\"80\",\"160\",\"240\"],"
      "\"module_set\":{\"fixed\":true,\"locked\":true,\"open\":true},"
      "\"fixed_outputs\":\"relay\","
      "\"net\":{\"uplinks\":[\"eth\"],\"ap_modes\":[\"service\"]},\"checks\":[]}",
      out);
}

// Board JSON of the RS485-CAN tfbus class (docs/tfbus-spec.md 1.3): firmware "tfbus", the class features (no lua or
// clu; tfbus_slave; mqtt for the notifier without mqtt_channels, operator 2026-11-25) and no Object Manager identity.
void test_board_json_tfbus()
{
  namespace rc = board_spec::waveshare_s3_rs485can;
  const BoardSpec tf = resolve(rc::kBoard, rc::kBoard.classes[class_index(rc::kBoard, Firmware::Tfbus)]);
  CheckReport report;
  BoardRuntime rt;
  rt.env = "waveshare-s3-rs485can-n16r8-tfbus";
  rt.checks = &report;
  JsonDocument doc;
  fill_board(doc.to<JsonObject>(), tf, rc::kVariant_n16r8_tfbus, rt);
  TEST_ASSERT_EQUAL_STRING("tfbus", doc["firmware"].as<const char *>());
  TEST_ASSERT_EQUAL_STRING("n16r8_tfbus", doc["variant"].as<const char *>());
  TEST_ASSERT_EQUAL_size_t(0, doc["identities"].size());
  char out[256];
  serializeJson(doc["features"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("[\"wifi\",\"psram\",\"rtc\",\"tfbus_slave\",\"mqtt\",\"ws_push\",\"notify\"]", out);
}

// "tfbus_modules": the offered types in the TfbusSpec order in the tfbus class (RS485-CAN: MINI only, then every
// type), no key in a class without tfbus_slave.
void test_board_tfbus_modules()
{
  namespace rc = board_spec::waveshare_s3_rs485can;
  BoardSpec tf = resolve(rc::kBoard, rc::kBoard.classes[class_index(rc::kBoard, Firmware::Tfbus)]);
  BoardRuntime rt;
  char out[96];
  JsonDocument doc;
  fill_board(doc.to<JsonObject>(), tf, rc::kVariant_n16r8_tfbus, rt);
  serializeJson(doc["tfbus_modules"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("[\"din_mini\"]", out);
  tf.tfbus.module_types = { true, true, true };
  JsonDocument all;
  fill_board(all.to<JsonObject>(), tf, rc::kVariant_n16r8_tfbus, rt);
  serializeJson(all["tfbus_modules"], out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("[\"io_din8\",\"din_mini\",\"smartpanel\"]", out);
  const BoardSpec &dk = board_spec::esp32s3_devkit::kSpec;
  JsonDocument full;
  fill_board(full.to<JsonObject>(), dk, dk.variants[0], rt);
  TEST_ASSERT_TRUE(full["tfbus_modules"].isNull());
}

// firmware_name(): the name of every class, "" outside the enum.
void test_firmware_name()
{
  TEST_ASSERT_EQUAL_STRING("full", firmware_name(Firmware::Full));
  TEST_ASSERT_EQUAL_STRING("tfbus", firmware_name(Firmware::Tfbus));
  TEST_ASSERT_EQUAL_STRING("gatealarm", firmware_name(Firmware::GateAlarm));
  TEST_ASSERT_EQUAL_STRING("", firmware_name(static_cast<Firmware>(3)));
}

// ws_push (operator 2026-11-02) is named "ws_push"; every full, tfbus and gatealarm class of every board has it.
void test_feature_name_ws_push()
{
  Features f{};
  f.ws_push = true;
  const char *names[kFeatureCount];
  TEST_ASSERT_EQUAL_size_t(1, feature_names(f, names, kFeatureCount));
  TEST_ASSERT_EQUAL_STRING("ws_push", names[0]);
  size_t with = 0;
  for (const BoardDef *d : { &board_spec::esp32s3_devkit::kBoard, &board_spec::kc868_a2v3::kBoard,
                             &board_spec::kc868_a8::kBoard, &board_spec::waveshare_s3_lcd43::kBoard,
                             &board_spec::waveshare_s3_rs485can::kBoard })
  {
    for (uint8_t i = 0; i < d->class_count; ++i)
    {
      TEST_ASSERT_TRUE(d->classes[i].features.ws_push);
      with += 1;
    }
  }
  // Full and tfbus classes plus the gatealarm classes of the DevKitC-1 and the RS485-CAN (op. 2026-12-02).
  TEST_ASSERT_EQUAL_size_t(8, with);
}

// notify (operator 2026-11-25) is named "notify", last in the name list; every class of every board has it.
void test_feature_name_notify()
{
  Features f{};
  f.notify = true;
  const char *names[kFeatureCount];
  TEST_ASSERT_EQUAL_size_t(1, feature_names(f, names, kFeatureCount));
  TEST_ASSERT_EQUAL_STRING("notify", names[0]);
  size_t with = 0;
  for (const BoardDef *d : { &board_spec::esp32s3_devkit::kBoard, &board_spec::kc868_a2v3::kBoard,
                             &board_spec::kc868_a8::kBoard, &board_spec::waveshare_s3_lcd43::kBoard,
                             &board_spec::waveshare_s3_rs485can::kBoard })
  {
    for (uint8_t i = 0; i < d->class_count; ++i)
    {
      TEST_ASSERT_TRUE(d->classes[i].features.notify);
      with += 1;
    }
  }
  TEST_ASSERT_EQUAL_size_t(8, with);
}

// oled_service (Z-793) is named "oled_service", and only the KC868-A2v3 has it.
void test_feature_name_oled_service()
{
  Features f{};
  f.oled_service = true;
  const char *names[kFeatureCount];
  TEST_ASSERT_EQUAL_size_t(1, feature_names(f, names, kFeatureCount));
  TEST_ASSERT_EQUAL_STRING("oled_service", names[0]);
  TEST_ASSERT_TRUE(board_spec::kc868_a2v3::kSpec.features.oled_service);
  TEST_ASSERT_FALSE(board_spec::esp32s3_devkit::kSpec.features.oled_service);
  TEST_ASSERT_FALSE(board_spec::waveshare_s3_lcd43::kSpec.features.oled_service);
  TEST_ASSERT_FALSE(board_spec::waveshare_s3_rs485can::kSpec.features.oled_service);
  TEST_ASSERT_FALSE(board_spec::kc868_a8::kSpec.features.oled_service);
}

// Runs every test of the suite.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_board_json_tfbus);
  RUN_TEST(test_firmware_name);
  RUN_TEST(test_exact_match_has_no_result);
  RUN_TEST(test_partitions_below_flash_no_result);
  RUN_TEST(test_chip_mismatch);
  RUN_TEST(test_flash_smaller_than_variant);
  RUN_TEST(test_flash_larger);
  RUN_TEST(test_psram_missing);
  RUN_TEST(test_partition_beyond_header_flash);
  RUN_TEST(test_usable_flash_and_partition_fits);
  RUN_TEST(test_matching_variant);
  RUN_TEST(test_names_and_env);
  RUN_TEST(test_feature_names);
  RUN_TEST(test_feature_name_gate_alarm);
  RUN_TEST(test_feature_names_usb_console);
  RUN_TEST(test_feature_name_oled_service);
  RUN_TEST(test_feature_name_ws_push);
  RUN_TEST(test_feature_name_notify);
  RUN_TEST(test_feature_names_without_lua_and_psram);
  RUN_TEST(test_limits_json);
  RUN_TEST(test_limits_json_without_modbus_feature);
  RUN_TEST(test_board_json_devkit);
  RUN_TEST(test_board_identities_without_modbus);
  RUN_TEST(test_board_identities_gatealarm);
  RUN_TEST(test_board_cpu_clocks);
  RUN_TEST(test_board_tfbus_modules);
  RUN_TEST(test_board_module_set_flags);
  RUN_TEST(test_board_fixed_outputs);
  RUN_TEST(test_board_module_set_open);
  RUN_TEST(test_board_json_suggestion_eth_device);
  RUN_TEST(test_net_offer);
  RUN_TEST(test_net_offer_without_wifi);
  RUN_TEST(test_board_json_device_state);
  RUN_TEST(test_core_labels);
  RUN_TEST(test_image_chip_refusal);
  RUN_TEST(test_kc868_exact_match_and_psram_missing);
  RUN_TEST(test_net_offer_rmii);
  RUN_TEST(test_board_json_kc868);
  return UNITY_END();
}
