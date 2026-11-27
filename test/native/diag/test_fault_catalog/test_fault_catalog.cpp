// Native tests of the fault catalogue (lib/diag/diag_faults fault_catalog.h): code format and uniqueness, text rule,
// count, selectable and default flags, removed codes, needed() per Need, the board join and the tfbus catalogue.
// Run: bash .claude/skills/openclu-coding/test.sh test_fault_catalog
#include <unity.h>

#include <cstring>
#include <string_view>

#include "fault_catalog.h"
#include "bsp/boards/waveshare_s3_rs485can/board_spec.h"

using board_model::Features;
using faults::Need;

namespace
{

// Features of an image with every feature on, built field by field.
constexpr Features all_features()
{
  Features f{};
  f.display = f.touch = f.smartpanel = f.assets = f.wifi = f.ethernet = f.mqtt_tls = true;
  f.onewire = f.rs485 = f.modbus = f.i2c_expander = f.adc_value = f.lua = f.psram = f.rtc = true;
  f.clu = f.tfbus_slave = f.mqtt = f.oled_service = f.gate_alarm = true;
  return f;
}

constexpr Features kNone{};
constexpr Features kAll = all_features();
// Features of the RS485-CAN tfbus class (the real board spec).
namespace rc = board_spec::waveshare_s3_rs485can;
constexpr Features kTfbus = rc::kBoard.classes[board_model::class_index(rc::kBoard, board_model::Firmware::Tfbus)]
                                .features;

// Number of full-catalogue codes whose need is `need`.
std::size_t count_need(Need need)
{
  std::size_t n = 0;
  for (std::size_t i = 0; i < faults::kFullCount; ++i)
  {
    n += faults::need_of(i) == need ? 1 : 0;
  }
  return n;
}

} // namespace

// Nothing to reset: the catalogue is constant.
void setUp() {}
// Nothing to clean up.
void tearDown() {}

// Every code is <area>.<name>, unique, its text ASCII and at most 40 characters (valid()), and a broken row fails.
void test_codes_and_texts_valid()
{
  TEST_ASSERT_TRUE(faults::valid(faults::kFull.data(), faults::kFull.size()));
  const notify::CatalogEntry bad_code[] = { { "sys", notify::Severity::Error, "x", "subsystem", true, true } };
  TEST_ASSERT_FALSE(faults::valid(bad_code, 1));
  const notify::CatalogEntry long_text[] = {
    { "sys.a", notify::Severity::Error, "12345678901234567890123456789012345678901", "subsystem", true, true }
  };
  TEST_ASSERT_FALSE(faults::valid(long_text, 1));
  const notify::CatalogEntry at_limit[] = {
    { "sys.a", notify::Severity::Error, "1234567890123456789012345678901234567890", "subsystem", true, true }
  };
  TEST_ASSERT_TRUE(faults::valid(at_limit, 1));
  const notify::CatalogEntry twice[] = { { "sys.a", notify::Severity::Error, "x", "subsystem", true, true },
                                         { "sys.a", notify::Severity::Error, "y", "subsystem", true, true } };
  TEST_ASSERT_FALSE(faults::valid(twice, 2));
  const notify::CatalogEntry non_ascii[] = {
    { "sys.a", notify::Severity::Error, "\xc5\x82", "subsystem", true, true }
  };
  TEST_ASSERT_FALSE(faults::valid(non_ascii, 1));
}

// 202 codes in total, each Need has at least one code, and the counts per need add up.
void test_count_202_every_need()
{
  TEST_ASSERT_EQUAL_UINT32(202, faults::kFullCount);
  std::size_t sum = 0;
  for (uint8_t n = 0; n <= static_cast<uint8_t>(Need::GateAlarm); ++n)
  {
    const std::size_t c = count_need(static_cast<Need>(n));
    TEST_ASSERT_TRUE_MESSAGE(c > 0, faults::need_name(static_cast<Need>(n)));
    sum += c;
  }
  TEST_ASSERT_EQUAL_UINT32(202, sum);
  TEST_ASSERT_EQUAL_UINT32(4, count_need(Need::Portal));
}

// selectable is false only for sys.noAdminPassword (D10).
void test_selectable_only_admin_password_off()
{
  for (const notify::CatalogEntry &e : faults::kFull)
  {
    TEST_ASSERT_EQUAL_MESSAGE(std::strcmp(e.code, "sys.noAdminPassword") != 0, e.selectable, e.code);
  }
}

// Diagnostic counters default off (D4): a counter code is off, a lasting fault on.
void test_default_enabled()
{
  TEST_ASSERT_FALSE(faults::kFull[faults::code("sys.logRawIdf")].default_enabled);
  TEST_ASSERT_FALSE(faults::kFull[faults::code("display.switchLate")].default_enabled);
  TEST_ASSERT_FALSE(faults::kFull[faults::code("clu.luaError")].default_enabled);
  TEST_ASSERT_TRUE(faults::kFull[faults::code("storage.unmounted")].default_enabled);
  TEST_ASSERT_TRUE(faults::kFull[faults::code("sys.timeInvalid")].default_enabled);
}

// Removed codes (D6, D16) are absent; the new time codes are present with their texts and severities.
void test_removed_and_time_codes()
{
  TEST_ASSERT_EQUAL_UINT8(faults::kNoIndex, faults::find_index("sys.otaUnconfirmed"));
  TEST_ASSERT_EQUAL_UINT8(faults::kNoIndex, faults::find_index("net.timeNotSynced"));
  TEST_ASSERT_EQUAL_UINT8(faults::kNoIndex, faults::find_index("board.rtcNoTime"));
  const notify::CatalogEntry &t = faults::kFull[faults::code("sys.timeInvalid")];
  TEST_ASSERT_EQUAL_STRING("Brak waznego czasu (RTC ani NTP)", t.text);
  TEST_ASSERT_TRUE(t.severity == notify::Severity::Warning);
  TEST_ASSERT_TRUE(faults::need_of(faults::code("board.rtcInvalid")) == Need::Rtc);
}

// Severities of the supervisor decisions (D2, D3): critical gate alarm and web server, error touch.
void test_decided_severities()
{
  TEST_ASSERT_TRUE(faults::kFull[faults::code("sys.webServerDown")].severity == notify::Severity::Critical);
  TEST_ASSERT_TRUE(faults::kFull[faults::code("gate.alarmPanelSilent")].severity == notify::Severity::Critical);
  TEST_ASSERT_TRUE(faults::kFull[faults::code("clu.noProject")].severity == notify::Severity::Critical);
  TEST_ASSERT_TRUE(faults::kFull[faults::code("display.touchDead")].severity == notify::Severity::Error);
  TEST_ASSERT_EQUAL_UINT8(0, faults::code("sys.safeMode"));
}

// needed(): every Need false with no feature (except Always) and true with every feature; portal only by its flag.
void test_needed_per_need()
{
  for (uint8_t n = 0; n <= static_cast<uint8_t>(Need::GateAlarm); ++n)
  {
    const Need need = static_cast<Need>(n);
    const bool portal = need == Need::Portal;
    const bool lite = need == Need::Lite; // the static engine is the image without Lua
    TEST_ASSERT_EQUAL_MESSAGE(need == Need::Always, faults::needed(need, kNone, false), faults::need_name(need));
    TEST_ASSERT_EQUAL_MESSAGE(!lite, faults::needed(need, kAll, true), faults::need_name(need));
    TEST_ASSERT_EQUAL_MESSAGE(!portal && !lite, faults::needed(need, kAll, false), faults::need_name(need));
  }
  Features lite{};
  lite.clu = true;
  TEST_ASSERT_TRUE(faults::needed(Need::Lite, lite, false));
  TEST_ASSERT_FALSE(faults::needed(Need::Lua, lite, false));
  lite.lua = true;
  TEST_ASSERT_FALSE(faults::needed(Need::Lite, lite, false));
  TEST_ASSERT_EQUAL_STRING("?", faults::need_name(static_cast<Need>(200)));
}

// join(): a board without features has only the Always codes, in order; one with everything (Lua, so no static
// engine codes) and the portal has the 198 others in catalogue order, without the portal 194.
void test_join_boards()
{
  constexpr auto none = faults::join<kNone, false>();
  TEST_ASSERT_EQUAL_UINT32(count_need(Need::Always), none.size());
  TEST_ASSERT_EQUAL_STRING("sys.safeMode", none[0].code);
  for (const notify::CatalogEntry &e : none)
  {
    TEST_ASSERT_TRUE(faults::need_of(faults::find_index(e.code)) == Need::Always);
    TEST_ASSERT_TRUE(std::string_view(e.code).substr(0, 7) != "display");
  }
  constexpr auto all = faults::join<kAll, true>();
  TEST_ASSERT_EQUAL_UINT32(202 - count_need(Need::Lite), all.size());
  std::size_t k = 0;
  for (std::size_t i = 0; i < faults::kFullCount; ++i)
  {
    if (faults::need_of(i) != Need::Lite)
    {
      TEST_ASSERT_EQUAL_STRING(faults::kFull[i].code, all[k++].code);
    }
  }
  constexpr auto no_portal = faults::join<kAll, false>();
  TEST_ASSERT_EQUAL_UINT32(198 - count_need(Need::Lite), no_portal.size());
}

// The tfbus image (RS485-CAN tfbus class, broker session for the notifier only, operator 2026-11-25): the broker codes
// (Need::Mqtt) are in its catalogue, the channel codes (Need::MqttChannels), the TLS code and the CLU codes are not.
void test_tfbus_catalogue_broker_codes_only()
{
  static constexpr auto cat = faults::join<kTfbus, false>();
  const auto has = [](std::string_view code)
  {
    for (const notify::CatalogEntry &e : cat)
    {
      if (code == e.code)
      {
        return true;
      }
    }
    return false;
  };
  TEST_ASSERT_TRUE(has("mqtt.settingsInvalid"));
  TEST_ASSERT_TRUE(has("mqtt.noBroker"));
  TEST_ASSERT_TRUE(has("mqtt.flapping"));
  TEST_ASSERT_FALSE(has("mqtt.mirrorNoMemory"));
  TEST_ASSERT_FALSE(has("mqtt.tlsInsecure"));
  TEST_ASSERT_FALSE(has("mqtt.channelsConfig"));
  TEST_ASSERT_FALSE(has("mqtt.pluginNoMemory"));
  TEST_ASSERT_FALSE(has("plugin.taskFailed"));
  TEST_ASSERT_TRUE(faults::needed(Need::Mqtt, kTfbus, false));
  TEST_ASSERT_FALSE(faults::needed(Need::MqttChannels, kTfbus, false));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_codes_and_texts_valid);
  RUN_TEST(test_count_202_every_need);
  RUN_TEST(test_selectable_only_admin_password_off);
  RUN_TEST(test_default_enabled);
  RUN_TEST(test_removed_and_time_codes);
  RUN_TEST(test_decided_severities);
  RUN_TEST(test_needed_per_need);
  RUN_TEST(test_join_boards);
  RUN_TEST(test_tfbus_catalogue_broker_codes_only);
  return UNITY_END();
}
