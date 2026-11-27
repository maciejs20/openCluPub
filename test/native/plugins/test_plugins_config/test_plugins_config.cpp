// Purpose: host tests of the plugin configuration logic of lib/plugins/plugins_model (docs/clu-plugins.md 7), run on
// the PC: pio test -e native.  Covers binding kind compatibility and binding irregularities, the FieldSpec
// visibility condition and object parsing, the whole ESP32 configuration from JSON (modes against the pin
// capabilities, boot pin, ranges, other board, write and read back) and the classification of instance files.
#include <unity.h>

#include <ArduinoJson.h>

#include <cstdio>
#include <cstring>

#include "channel_binding.h"
#include "esp32_config.h"
#include "field_spec.h"
#include "instance_file.h"
#include "output_policy.h"
#include "plugin_health.h"

#include "bsp/boards/kc868_a2v3/board_spec.h"
#include "bsp/boards/kc868_a8/board_spec.h"

using namespace board_model;
using namespace plugins;

void setUp() {}
void tearDown() {}

namespace
{

constexpr char kBoard[] = "test-board";

// Test board: GPIO0 with a role (never a channel), GPIO6 free with all caps, GPIO7 free boot pin
// (input only), GPIO8 free digital input only, GPIO11 of the "sd" function.
const BoardPin kPins[] = {
    {0, Role::LcdData, kCapNone, true, "", "ekran"},
    {6, Role::None, kCapDin | kCapDout | kCapAin, false, "Sensor", ""},
    {7, Role::None, kCapDin | kCapDout, true, "", ""},
    {8, Role::None, kCapDin, false, "", ""},
    {11, Role::SdSpi, kCapNone, false, "microSD", "microSD MOSI"},
};
constexpr uint8_t kPinCount = sizeof kPins / sizeof kPins[0];
const char *const kSdModes[] = {"gpio", "sd"};
const uint8_t kSdPins[] = {11};
const BoardFunction kFns[] = {{"sd", "microSD", kSdModes, 2, kSdPins, 1, kCapDin | kCapDout, ""}};
constexpr uint8_t kFnCount = 1;
const uint8_t kModeSd[] = {1};

// Parses `json` as an ESP32 file of the test board with the functions in mode `fn_modes`.
Esp32ConfigResult parse(const char *json, Esp32Config &out, const uint8_t *fn_modes = nullptr)
{
  JsonDocument doc;
  deserializeJson(doc, json);
  return esp32_config_parse(doc.as<JsonVariantConst>(), kBoard, kPins, kPinCount, kFns, kFnCount, fn_modes, out);
}

// Channels of the binding tests: an input, an output, an analog input and a disabled channel.
const ChannelRef kChannels[] = {
    {"gpio6", ChannelKind::DigitalIn, true},
    {"gpio7", ChannelKind::DigitalOut, true},
    {"gpio8", ChannelKind::ValueIn, true},
    {"gpio11", ChannelKind::DigitalIn, false},
};

// Asserts the binding issue of `target` on a port of direction `dir`.
void expect_binding(BindingIssue expected, const char *target, PortDir dir)
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(expected),
                        static_cast<int>(check_binding(target, dir, "esp32", kChannels, 4)));
}

} // namespace

// ---------------------------------------------------------------------------
// Binding kinds and irregularities (4.4)
// ---------------------------------------------------------------------------

// The kind table of 4.4, every pair.
void test_binding_kind_table()
{
  TEST_ASSERT_TRUE(binding_compatible(ChannelKind::DigitalIn, PortDir::In));
  TEST_ASSERT_FALSE(binding_compatible(ChannelKind::DigitalIn, PortDir::Out));
  TEST_ASSERT_FALSE(binding_compatible(ChannelKind::DigitalIn, PortDir::Value));
  TEST_ASSERT_TRUE(binding_compatible(ChannelKind::DigitalOut, PortDir::Out));
  TEST_ASSERT_FALSE(binding_compatible(ChannelKind::DigitalOut, PortDir::In));
  TEST_ASSERT_FALSE(binding_compatible(ChannelKind::DigitalOut, PortDir::Value));
  TEST_ASSERT_TRUE(binding_compatible(ChannelKind::ValueOut, PortDir::Out));
  TEST_ASSERT_TRUE(binding_compatible(ChannelKind::ValueOut, PortDir::Value));
  TEST_ASSERT_FALSE(binding_compatible(ChannelKind::ValueOut, PortDir::In));
}

// An analog channel goes to an IO input (through its threshold), never to an output.
void test_binding_analog_to_input_through_threshold()
{
  TEST_ASSERT_TRUE(binding_compatible(ChannelKind::ValueIn, PortDir::In));
  TEST_ASSERT_FALSE(binding_compatible(ChannelKind::ValueIn, PortDir::Out));
  expect_binding(BindingIssue::None, "esp32/gpio8", PortDir::In);
  expect_binding(BindingIssue::KindMismatch, "esp32/gpio8", PortDir::Out);
}

// Port input <-> input channel and output <-> output channel; crossed pairs are a mismatch.
void test_binding_input_and_output_channels()
{
  expect_binding(BindingIssue::None, "esp32/gpio6", PortDir::In);
  expect_binding(BindingIssue::None, "esp32/gpio7", PortDir::Out);
  expect_binding(BindingIssue::KindMismatch, "esp32/gpio6", PortDir::Out);
  expect_binding(BindingIssue::KindMismatch, "esp32/gpio7", PortDir::In);
}

// A missing channel is an irregularity of the binding (4.4), not a rejected value.
void test_binding_missing_channel_is_issue()
{
  expect_binding(BindingIssue::UnknownChannel, "esp32/gpio99", PortDir::In);
  expect_binding(BindingIssue::UnknownPlugin, "pcf1/p0", PortDir::In);
}

// A disabled channel is an irregularity of its own, checked before the kind.
void test_binding_disabled_channel_is_issue()
{
  expect_binding(BindingIssue::ChannelDisabled, "esp32/gpio11", PortDir::In);
  expect_binding(BindingIssue::ChannelDisabled, "esp32/gpio11", PortDir::Out);
}

// No target and screen elements have no plugin issue; a broken plugin target does.
void test_binding_empty_and_screen_targets()
{
  expect_binding(BindingIssue::None, "", PortDir::In);
  expect_binding(BindingIssue::None, "button3", PortDir::In);
  expect_binding(BindingIssue::None, "led.3", PortDir::Out);
  expect_binding(BindingIssue::BadTarget, "esp32/", PortDir::In);
  expect_binding(BindingIssue::BadTarget, "ESP32/gpio6", PortDir::In);
}

// target_names_channel matches the exact "<plugin>/<channel>" only.
void test_target_names_channel_exact()
{
  TEST_ASSERT_TRUE(target_names_channel("esp32/gpio6", "esp32", "gpio6"));
  TEST_ASSERT_FALSE(target_names_channel("gpio6", "esp32", "gpio6"));
  TEST_ASSERT_FALSE(target_names_channel("esp32/gpio61", "esp32", "gpio6"));
  TEST_ASSERT_FALSE(target_names_channel("esp32/gpio", "esp32", "gpio6"));
  TEST_ASSERT_FALSE(target_names_channel("esp321/gpio6", "esp32", "gpio6"));
  TEST_ASSERT_FALSE(target_names_channel("", "esp32", "gpio6"));
}

// ---------------------------------------------------------------------------
// FieldSpec visibility and object parsing
// ---------------------------------------------------------------------------

// The condition is evaluated on the configuration values: debounce and pull-up only in mode "din".
void test_field_visible_when_on_config()
{
  int32_t v[kEspFieldCount] = {};
  field_defaults(kEsp32ChannelFields, kEspFieldCount, v);
  v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Din);
  TEST_ASSERT_TRUE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldDebounce, v));
  TEST_ASSERT_TRUE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldPullup, v));
  v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Dout);
  TEST_ASSERT_FALSE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldDebounce, v));
  TEST_ASSERT_FALSE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldPullup, v));
  TEST_ASSERT_TRUE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldMode, v));
}

// The condition chain: "value" only in mode ain, "scale_mv" only with value, the thresholds only without it; a
// field whose controller is hidden is hidden too (din with value 1 left over shows neither branch).
void test_field_visible_chain()
{
  int32_t v[kEspFieldCount] = {};
  field_defaults(kEsp32ChannelFields, kEspFieldCount, v);
  v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Ain);
  TEST_ASSERT_TRUE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldValue, v));
  TEST_ASSERT_TRUE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldLow, v));
  TEST_ASSERT_FALSE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldScale, v));
  v[kEspFieldValue] = 1;
  TEST_ASSERT_FALSE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldLow, v));
  TEST_ASSERT_FALSE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldHigh, v));
  TEST_ASSERT_TRUE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldScale, v));
  v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Din);
  TEST_ASSERT_FALSE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldValue, v));
  TEST_ASSERT_FALSE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldScale, v));
  v[kEspFieldValue] = 0;
  TEST_ASSERT_FALSE(field_visible(kEsp32ChannelFields, kEspFieldCount, kEspFieldLow, v));
  // A cycle in a description ends hidden.
  const FieldSpec loop[] = {{"a", "A", FieldType::Bool, 0, 1, 0, nullptr, {"b", 0}, nullptr},
                            {"b", "B", FieldType::Bool, 0, 1, 0, nullptr, {"a", 0}, nullptr}};
  const int32_t z[] = {0, 0};
  TEST_ASSERT_FALSE(field_visible(loop, 2, 0, z));
}

// A condition naming a field the description does not have hides the field.
void test_field_visible_unknown_condition_field_hidden()
{
  const FieldSpec fields[] = {{"a", "A", FieldType::Bool, 0, 1, 0, nullptr, {"missing", 1}, nullptr}};
  const int32_t v[] = {0};
  TEST_ASSERT_FALSE(field_visible(fields, 1, 0, v));
}

// A hidden field in the object is neither validated nor kept: it falls back to its default.
void test_parse_fields_hidden_value_ignored()
{
  int32_t v[kEspFieldCount] = {};
  field_defaults(kEsp32ChannelFields, kEspFieldCount, v);
  JsonDocument doc;
  deserializeJson(doc, R"({"mode":"dout","debounce_ms":99999,"pullup":false})");
  const FieldParseResult r = parse_fields(doc.as<JsonObjectConst>(), kEsp32ChannelFields, kEspFieldCount, v);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_INT(0, v[kEspFieldDebounce]);
  TEST_ASSERT_EQUAL_INT(1, v[kEspFieldPullup]);
}

// Wrong JSON type, unknown key and unknown enum text are rejected and leave the values unchanged.
void test_parse_fields_rejects_and_keeps_values()
{
  int32_t v[kEspFieldCount] = {};
  field_defaults(kEsp32ChannelFields, kEspFieldCount, v);
  JsonDocument doc;
  deserializeJson(doc, R"({"mode":"din","debounce_ms":"20"})");
  FieldParseResult r = parse_fields(doc.as<JsonObjectConst>(), kEsp32ChannelFields, kEspFieldCount, v);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::BadType), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_INT(kEspFieldDebounce, r.field);
  TEST_ASSERT_EQUAL_INT(0, v[kEspFieldMode]);
  deserializeJson(doc, R"({"colour":1})");
  r = parse_fields(doc.as<JsonObjectConst>(), kEsp32ChannelFields, kEspFieldCount, v);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::Unknown), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_INT(kNoField, r.field);
  deserializeJson(doc, R"({"mode":"pwm"})");
  r = parse_fields(doc.as<JsonObjectConst>(), kEsp32ChannelFields, kEspFieldCount, v);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::BadEnum), static_cast<int>(r.error));
}

// The form description: enum default and condition as text, ranges for numbers.
void test_field_specs_to_json_description()
{
  JsonDocument doc;
  field_specs_to_json(doc.to<JsonArray>(), kEsp32ChannelFields, kEspFieldCount);
  char text[1024] = {};
  serializeJson(doc[kEspFieldDebounce], text, sizeof text);
  TEST_ASSERT_EQUAL_STRING(
      R"({"id":"debounce_ms","label":"Czas odbić styku [ms]","type":"int","min":0,"max":1000,"default":0,)"
      R"("visible_when":{"field":"mode","value":"din"}})",
      text);
  TEST_ASSERT_EQUAL_STRING("off", doc[0]["default"].as<const char *>());
  TEST_ASSERT_EQUAL_STRING("wejście analogowe – próg", doc[0]["labels"][3].as<const char *>());
  // A bool condition is a JSON boolean (the page compares it with the option value).
  serializeJson(doc[kEspFieldScale]["visible_when"], text, sizeof text);
  TEST_ASSERT_EQUAL_STRING(R"({"field":"value","value":true})", text);
}

// ---------------------------------------------------------------------------
// ESP32 configuration from JSON
// ---------------------------------------------------------------------------

// Without channels every channel is off; the channels are the free pins and the function pins.
void test_esp32_defaults_from_board()
{
  Esp32Config cfg;
  esp32_config_defaults(kPins, kPinCount, kFns, kFnCount, cfg);
  TEST_ASSERT_EQUAL_UINT8(4, cfg.count);
  TEST_ASSERT_EQUAL_STRING("gpio6", cfg.ch[0].id);
  TEST_ASSERT_EQUAL_STRING("gpio7", cfg.ch[1].id);
  TEST_ASSERT_EQUAL_STRING("gpio8", cfg.ch[2].id);
  TEST_ASSERT_EQUAL_STRING("gpio11", cfg.ch[3].id);
  TEST_ASSERT_EQUAL_STRING("ESP32", cfg.name);
  for (uint8_t i = 0; i < cfg.count; ++i)
  {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Off), static_cast<int>(esp32_mode(cfg.ch[i])));
  }
}

// A valid file sets the modes and options of its channels; the others keep the defaults.
void test_esp32_parse_ok()
{
  Esp32Config cfg;
  const Esp32ConfigResult r = parse(
      R"({"type":"esp32","name":"Piny","schema":1,"board":"test-board","channels":{)"
      R"("gpio6":{"mode":"ain","low":100,"high":200},"gpio11":{"mode":"dout"},)"
      R"("gpio8":{"mode":"din","invert":true,"pullup":false,"debounce_ms":50}}})",
      cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("Piny", cfg.name);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Ain), static_cast<int>(esp32_mode(cfg.ch[0])));
  TEST_ASSERT_EQUAL_INT(100, cfg.ch[0].v[kEspFieldLow]);
  TEST_ASSERT_EQUAL_INT(200, cfg.ch[0].v[kEspFieldHigh]);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Off), static_cast<int>(esp32_mode(cfg.ch[1])));
  TEST_ASSERT_EQUAL_INT(1, cfg.ch[2].v[kEspFieldInvert]);
  TEST_ASSERT_EQUAL_INT(0, cfg.ch[2].v[kEspFieldPullup]);
  TEST_ASSERT_EQUAL_INT(50, cfg.ch[2].v[kEspFieldDebounce]);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Dout), static_cast<int>(esp32_mode(cfg.ch[3])));
}

// Without analog inputs and without an Ain channel: none.
void test_analog_channel_absent_without_ain()
{
  Esp32Config cfg;
  cfg.count = 2;
  cfg.ch[0].v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Din);
  cfg.ch[1].v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Dout);
  TEST_ASSERT_EQUAL_INT(-1, first_analog_channel(cfg, false));
}

// Without analog inputs the first of two Ain channels is reported.
void test_analog_channel_first_ain_found()
{
  Esp32Config cfg;
  cfg.count = 3;
  cfg.ch[0].v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Din);
  cfg.ch[1].v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Ain);
  cfg.ch[2].v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Ain);
  TEST_ASSERT_EQUAL_INT(1, first_analog_channel(cfg, false));
}

// A board with analog inputs accepts Ain channels.
void test_analog_channel_ignored_with_adc()
{
  Esp32Config cfg;
  cfg.count = 1;
  cfg.ch[0].v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Ain);
  TEST_ASSERT_EQUAL_INT(-1, first_analog_channel(cfg, true));
}

// A file written before 0.2.37 with the removed option "safe" is read without error (the key is ignored, the
// other options apply) and the next save no longer has it.
void test_esp32_legacy_safe_key_dropped()
{
  Esp32Config cfg;
  const Esp32ConfigResult r = parse(
      R"({"type":"esp32","name":"Piny","schema":1,"board":"test-board","debounce_default_ms":0,"channels":{)"
      R"("gpio6":{"mode":"dout","safe":true},"gpio8":{"safe":false,"mode":"din","debounce_ms":30}}})",
      cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Dout), static_cast<int>(esp32_mode(cfg.ch[0])));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Din), static_cast<int>(esp32_mode(cfg.ch[2])));
  TEST_ASSERT_EQUAL_INT(30, cfg.ch[2].v[kEspFieldDebounce]);
  JsonDocument scratch;
  char text[512] = {};
  esp32_config_write(cfg, kBoard, scratch, text, sizeof text);
  TEST_ASSERT_NULL(std::strstr(text, "safe"));
  TEST_ASSERT_NOT_NULL(std::strstr(text, R"("gpio6":{"mode":"dout"})"));
}

// A mode outside the pin's capabilities is rejected with the pin error and the channel.
void test_esp32_mode_outside_caps_rejected()
{
  Esp32Config cfg;
  const Esp32ConfigResult r = parse(
      R"({"type":"esp32","name":"E","schema":1,"board":"test-board","channels":{"gpio8":{"mode":"dout"}}})", cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Pin), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::CapsMismatch), static_cast<int>(r.pin));
  TEST_ASSERT_EQUAL_UINT8(2, r.channel);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Off), static_cast<int>(esp32_mode(cfg.ch[2])));
}

// A boot pin may be an input but never an output.
void test_esp32_boot_pin_as_output_rejected()
{
  Esp32Config cfg;
  Esp32ConfigResult r = parse(
      R"({"type":"esp32","name":"E","schema":1,"board":"test-board","channels":{"gpio7":{"mode":"dout"}}})", cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Pin), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::Strapping), static_cast<int>(r.pin));
  r = parse(R"({"type":"esp32","name":"E","schema":1,"board":"test-board","channels":{"gpio7":{"mode":"din"}}})",
            cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(r.error));
}

// Ranges: debounce 0..1000 and thresholds 0..4095, both ends and one beyond.
void test_esp32_ranges()
{
  Esp32Config cfg;
  Esp32ConfigResult r = parse(
      R"({"type":"esp32","name":"E","schema":1,"board":"test-board",)"
      R"("channels":{"gpio6":{"mode":"din","debounce_ms":1000}}})",
      cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(r.error));
  r = parse(
      R"({"type":"esp32","name":"E","schema":1,"board":"test-board",)"
      R"("channels":{"gpio6":{"mode":"din","debounce_ms":1001}}})",
      cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Field), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(FieldValidError::OutOfRange), static_cast<int>(r.field_error));
  TEST_ASSERT_EQUAL_UINT8(kEspFieldDebounce, r.field);
  TEST_ASSERT_EQUAL_UINT8(0, r.channel);
  r = parse(
      R"({"type":"esp32","name":"E","schema":1,"board":"test-board",)"
      R"("channels":{"gpio6":{"mode":"ain","low":0,"high":4095}}})",
      cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(r.error));
  r = parse(
      R"({"type":"esp32","name":"E","schema":1,"board":"test-board",)"
      R"("channels":{"gpio6":{"mode":"ain","low":0,"high":4096}}})",
      cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Field), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(kEspFieldHigh, r.field);
}

// The low threshold must be below the high one; equal is rejected.
void test_esp32_threshold_order()
{
  Esp32Config cfg;
  const Esp32ConfigResult r = parse(
      R"({"type":"esp32","name":"E","schema":1,"board":"test-board",)"
      R"("channels":{"gpio6":{"mode":"ain","low":500,"high":500}}})",
      cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Threshold), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(0, r.channel);
}

// A value channel: "value" and "scale_mv" are read and written back exactly, the thresholds are neither kept nor
// checked (equal thresholds pass); without "scale_mv" the pin default (0 on the test pin) applies; a threshold
// channel keeps "value": false and its thresholds.
void test_esp32_value_channel_round_trip()
{
  Esp32Config cfg;
  Esp32ConfigResult r = parse(R"({"type":"esp32","name":"E","schema":1,"board":"test-board","debounce_default_ms":0,)"
                              R"("channels":{"gpio6":{"mode":"ain","value":true,"scale_mv":5000,"low":5,"high":5}}})",
                              cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_TRUE(esp32_value_channel(cfg.ch[0]));
  TEST_ASSERT_EQUAL_INT(5000, cfg.ch[0].v[kEspFieldScale]);
  TEST_ASSERT_EQUAL_INT(1000, cfg.ch[0].v[kEspFieldLow]);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ChannelKind::AnalogValue),
                        static_cast<int>(esp32_channel_kind(esp32_mode(cfg.ch[0]), true)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ChannelKind::ValueIn),
                        static_cast<int>(esp32_channel_kind(esp32_mode(cfg.ch[0]))));
  JsonDocument scratch;
  char text[512] = {};
  esp32_config_write(cfg, kBoard, scratch, text, sizeof text);
  TEST_ASSERT_NOT_NULL(std::strstr(text, R"("gpio6":{"mode":"ain","value":true,"scale_mv":5000})"));
  Esp32Config back;
  r = parse(text, back);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_TRUE(esp32_config_equal(cfg, back));

  r = parse(R"({"type":"esp32","name":"E","schema":1,"board":"test-board",)"
            R"("channels":{"gpio6":{"mode":"ain","value":true}}})",
            cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_INT(0, cfg.ch[0].v[kEspFieldScale]);
  r = parse(R"({"type":"esp32","name":"E","schema":1,"board":"test-board",)"
            R"("channels":{"gpio6":{"mode":"ain","value":true,"scale_mv":30001}}})",
            cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Field), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(kEspFieldScale, r.field);

  r = parse(R"({"type":"esp32","name":"E","schema":1,"board":"test-board",)"
            R"("channels":{"gpio6":{"mode":"ain","low":10,"high":20}}})",
            cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_FALSE(esp32_value_channel(cfg.ch[0]));
  esp32_config_write(cfg, kBoard, scratch, text, sizeof text);
  TEST_ASSERT_NOT_NULL(std::strstr(text, R"("gpio6":{"mode":"ain","low":10,"high":20,"value":false})"));
}

// A file of another board is rejected; so is a file of another type and an unknown channel.
void test_esp32_other_board_type_and_channel()
{
  Esp32Config cfg;
  Esp32ConfigResult r = parse(R"({"type":"esp32","name":"E","schema":1,"board":"other"})", cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::File), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InstanceFileError::WrongBoard), static_cast<int>(r.file));
  r = parse(R"({"type":"pcf857x","name":"E","schema":1,"board":"test-board"})", cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::NotEsp32), static_cast<int>(r.error));
  r = parse(R"({"type":"esp32","name":"E","schema":1,"board":"test-board","channels":{"gpio0":{"mode":"din"}}})",
            cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::UnknownChannel), static_cast<int>(r.error));
  r = parse("[1]", cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::NotObject), static_cast<int>(r.error));
}

// A function pin: allowed when checked with mode "gpio" (nullptr at load), rejected in mode "sd".
void test_esp32_function_pin_depends_on_mode()
{
  Esp32Config cfg;
  const char *json =
      R"({"type":"esp32","name":"E","schema":1,"board":"test-board","channels":{"gpio11":{"mode":"din"}}})";
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(parse(json, cfg).error));
  const Esp32ConfigResult r = parse(json, cfg, kModeSd);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Pin), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(PinAllocError::FunctionBusy), static_cast<int>(r.pin));
}

// A rejected file leaves the defaults, not a half-applied configuration.
void test_esp32_rejected_leaves_defaults()
{
  Esp32Config cfg;
  parse(R"({"type":"esp32","name":"Nowa","schema":1,"board":"test-board","channels":{)"
        R"("gpio6":{"mode":"din"},"gpio8":{"mode":"dout"}}})",
        cfg);
  TEST_ASSERT_EQUAL_STRING("ESP32", cfg.name);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Off), static_cast<int>(esp32_mode(cfg.ch[0])));
}

// Exact file text, then save -> parse from scratch -> the same configuration.
void test_esp32_write_exact_and_round_trip()
{
  Esp32Config cfg;
  esp32_config_defaults(kPins, kPinCount, kFns, kFnCount, cfg);
  cfg.ch[0].v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Dout);
  cfg.ch[2].v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Din);
  JsonDocument scratch;
  char text[512] = {};
  const std::size_t n = esp32_config_write(cfg, kBoard, scratch, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING(
      R"({"type":"esp32","name":"ESP32","schema":1,"board":"test-board","debounce_default_ms":0,"channels":{)"
      R"("gpio6":{"mode":"dout"},"gpio7":{"mode":"off"},)"
      R"("gpio8":{"mode":"din","invert":false,"pullup":true,"debounce_ms":0},"gpio11":{"mode":"off"}}})",
      text);
  TEST_ASSERT_EQUAL_UINT(std::strlen(text), n);
  Esp32Config back;
  const Esp32ConfigResult r = parse(text, back);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_FALSE(r.legacy_debounce);
  TEST_ASSERT_TRUE(esp32_config_equal(cfg, back));
}

// N-7: a file without "debounce_default_ms" is legacy; the migration turns exactly 20 into 0 and keeps 19, 21 and
// 50; a second run changes nothing; a written file is no longer legacy.
void test_esp32_debounce_migration()
{
  Esp32Config cfg;
  const Esp32ConfigResult r = parse(
      R"({"type":"esp32","name":"Piny","schema":1,"board":"test-board","channels":{)"
      R"("gpio6":{"mode":"din","debounce_ms":20},"gpio7":{"mode":"din","debounce_ms":19},)"
      R"("gpio8":{"mode":"din","debounce_ms":21},"gpio11":{"mode":"din","debounce_ms":50}}})",
      cfg);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_TRUE(r.legacy_debounce);
  TEST_ASSERT_EQUAL_UINT8(1, esp32_migrate_debounce(cfg));
  TEST_ASSERT_EQUAL_INT(0, cfg.ch[0].v[kEspFieldDebounce]);
  TEST_ASSERT_EQUAL_INT(19, cfg.ch[1].v[kEspFieldDebounce]);
  TEST_ASSERT_EQUAL_INT(21, cfg.ch[2].v[kEspFieldDebounce]);
  TEST_ASSERT_EQUAL_INT(50, cfg.ch[3].v[kEspFieldDebounce]);
  TEST_ASSERT_EQUAL_UINT8(0, esp32_migrate_debounce(cfg));
  JsonDocument scratch;
  char text[512] = {};
  TEST_ASSERT_TRUE(esp32_config_write(cfg, kBoard, scratch, text, sizeof text) > 0);
  Esp32Config back;
  TEST_ASSERT_FALSE(parse(text, back).legacy_debounce);
  TEST_ASSERT_TRUE(esp32_config_equal(cfg, back));
}

// The writer refuses a buffer one byte too small and fits in the exact size.
void test_esp32_write_capacity_boundary()
{
  Esp32Config cfg;
  esp32_config_defaults(kPins, kPinCount, kFns, kFnCount, cfg);
  JsonDocument scratch;
  char text[512] = {};
  const std::size_t n = esp32_config_write(cfg, kBoard, scratch, text, sizeof text);
  TEST_ASSERT_TRUE(n > 0);
  char exact[512] = {};
  TEST_ASSERT_EQUAL_UINT(n, esp32_config_write(cfg, kBoard, scratch, exact, n + 1));
  TEST_ASSERT_EQUAL_UINT(0, esp32_config_write(cfg, kBoard, scratch, exact, n));
}

// Error texts and field paths of the API: option, mode on the pin, threshold, other board.
void test_esp32_error_text_and_field()
{
  Esp32Config cfg;
  char field[48] = {};
  Esp32ConfigResult r = parse(
      R"({"type":"esp32","name":"E","schema":1,"board":"test-board",)"
      R"("channels":{"gpio6":{"mode":"din","debounce_ms":1001}}})",
      cfg);
  TEST_ASSERT_EQUAL_STRING("wartość poza zakresem", esp32_config_error_text(r, cfg, field, sizeof field));
  TEST_ASSERT_EQUAL_STRING("channels.gpio6.debounce_ms", field);
  r = parse(R"({"type":"esp32","name":"E","schema":1,"board":"test-board","channels":{"gpio7":{"mode":"dout"}}})",
            cfg);
  TEST_ASSERT_EQUAL_STRING("pin rozruchowy nie może być wyjściem",
                           esp32_config_error_text(r, cfg, field, sizeof field));
  TEST_ASSERT_EQUAL_STRING("channels.gpio7.mode", field);
  r = parse(
      R"({"type":"esp32","name":"E","schema":1,"board":"test-board",)"
      R"("channels":{"gpio6":{"mode":"ain","low":9,"high":9}}})",
      cfg);
  TEST_ASSERT_EQUAL_STRING("próg dolny musi być mniejszy od górnego",
                           esp32_config_error_text(r, cfg, field, sizeof field));
  TEST_ASSERT_EQUAL_STRING("channels.gpio6.low", field);
  r = parse(R"({"type":"esp32","name":"E","schema":1,"board":"x"})", cfg);
  TEST_ASSERT_EQUAL_STRING("konfiguracja z innej płytki", esp32_config_error_text(r, cfg, field, sizeof field));
  TEST_ASSERT_EQUAL_STRING("board", field);
  r = parse(R"({"type":"esp32","name":"E","schema":1,"board":"test-board","channels":{"gpio99":{}}})", cfg);
  TEST_ASSERT_EQUAL_STRING("nieznany kanał", esp32_config_error_text(r, cfg, field, sizeof field));
  TEST_ASSERT_EQUAL_STRING("channels", field);
  TEST_ASSERT_EQUAL_STRING("nieznany kanał", esp32_config_error_text(r, cfg, nullptr, 0));
}

// One case per error code (and per common-file error): exact text and field path.
void test_esp32_error_text_every_code()
{
  Esp32Config cfg;
  esp32_config_defaults(kPins, kPinCount, kFns, kFnCount, cfg);
  char field[48] = {};
  // Checks text and field of one result.
  auto check = [&](const Esp32ConfigResult &r, const char *text, const char *path) {
    TEST_ASSERT_EQUAL_STRING(text, esp32_config_error_text(r, cfg, field, sizeof field));
    TEST_ASSERT_EQUAL_STRING(path, field);
  };
  Esp32ConfigResult r;
  check(r, "", "");
  r.error = Esp32ConfigError::NotObject;
  check(r, "konfiguracja musi być obiektem JSON", "");
  r.error = Esp32ConfigError::File;
  r.file = InstanceFileError::WrongBoard;
  check(r, "konfiguracja z innej płytki", "board");
  r.file = InstanceFileError::MissingBoard;
  check(r, "konfiguracja z innej płytki", "board");
  r.file = InstanceFileError::MissingName;
  check(r, "nazwa wtyczki: od 1 do 32 znaków", "name");
  r.file = InstanceFileError::NameTooLong;
  check(r, "nazwa wtyczki: od 1 do 32 znaków", "name");
  r.file = InstanceFileError::MissingType;
  check(r, "brak typu wtyczki", "type");
  r.file = InstanceFileError::MissingSchema;
  check(r, "nieznana wersja pliku konfiguracji", "schema");
  r.file = InstanceFileError::UnknownSchema;
  check(r, "nieznana wersja pliku konfiguracji", "schema");
  r.error = Esp32ConfigError::NotEsp32;
  check(r, "to nie jest konfiguracja wtyczki ESP32", "type");
  r.error = Esp32ConfigError::ChannelsNotObject;
  check(r, "kanały muszą być obiektem", "channels");
  r.error = Esp32ConfigError::UnknownChannel;
  check(r, "nieznany kanał", "channels");
  r.error = Esp32ConfigError::ChannelNotObject;
  r.channel = 0;
  char chan[48] = {};
  std::snprintf(chan, sizeof chan, "channels.%s", cfg.ch[0].id);
  check(r, "kanał musi być obiektem", chan);
  r.error = Esp32ConfigError::Field;
  r.field_error = FieldValidError::BadType;
  r.field = kNoField;
  check(r, "zły typ wartości", chan);
  r.error = Esp32ConfigError::Pin;
  r.pin = board_model::PinAllocError::FunctionBusy;
  std::snprintf(chan, sizeof chan, "channels.%s.mode", cfg.ch[0].id);
  check(r, "pin zajęty przez funkcję płytki", chan);
  r.error = Esp32ConfigError::Threshold;
  std::snprintf(chan, sizeof chan, "channels.%s.low", cfg.ch[0].id);
  check(r, "próg dolny musi być mniejszy od górnego", chan);
  r.error = static_cast<Esp32ConfigError>(200);
  check(r, "błędna konfiguracja", "");
}

// Allowed modes per pin: all on GPIO6, no output on the boot pin, input only on GPIO8, function pin
// only in mode "gpio".
void test_esp32_allowed_modes()
{
  const uint8_t off = 1u << 0, din = 1u << 1, dout = 1u << 2, ain = 1u << 3;
  const uint8_t gpio_mode[] = {0};
  TEST_ASSERT_EQUAL_HEX8(off | din | dout | ain, esp32_allowed_modes(6, kPins, kPinCount, kFns, kFnCount, gpio_mode));
  TEST_ASSERT_EQUAL_HEX8(off | din, esp32_allowed_modes(7, kPins, kPinCount, kFns, kFnCount, gpio_mode));
  TEST_ASSERT_EQUAL_HEX8(off | din, esp32_allowed_modes(8, kPins, kPinCount, kFns, kFnCount, gpio_mode));
  TEST_ASSERT_EQUAL_HEX8(off | din | dout, esp32_allowed_modes(11, kPins, kPinCount, kFns, kFnCount, gpio_mode));
  TEST_ASSERT_EQUAL_HEX8(off, esp32_allowed_modes(11, kPins, kPinCount, kFns, kFnCount, kModeSd));
}

// ---------------------------------------------------------------------------
// Instance files in the plugin directory
// ---------------------------------------------------------------------------

// Classifies one file text with the registry {"esp32"}.
InstanceIssue classify(const char *json)
{
  static const char *const kTypes[] = {"esp32"};
  JsonDocument doc;
  deserializeJson(doc, json);
  return classify_instance_file(doc.as<JsonVariantConst>(), kBoard, kTypes, 1);
}

// A file with an unknown type is an irregularity of the plugin list (not dropped, not "ok").
void test_instance_unknown_type_is_issue()
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InstanceIssue::UnknownType),
                        static_cast<int>(classify(R"({"type":"pcf857x","name":"P","schema":1,"board":"test-board"})")));
  // The type is reported even when the file is also for another board.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InstanceIssue::UnknownType),
                        static_cast<int>(classify(R"({"type":"mqtt","name":"M","schema":3,"board":"x"})")));
}

// The other classes: ok, not an object, invalid, other board, unknown schema, too long name.
void test_instance_classify_other_cases()
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InstanceIssue::Ok),
                        static_cast<int>(classify(R"({"type":"esp32","name":"E","schema":1,"board":"test-board"})")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InstanceIssue::NotObject), static_cast<int>(classify("nie json")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InstanceIssue::Invalid),
                        static_cast<int>(classify(R"({"name":"E","schema":1,"board":"test-board"})")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InstanceIssue::OtherBoard),
                        static_cast<int>(classify(R"({"type":"esp32","name":"E","schema":1,"board":"x"})")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(InstanceIssue::BadSchema),
                        static_cast<int>(classify(R"({"type":"esp32","name":"E","schema":2,"board":"test-board"})")));
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(InstanceIssue::Invalid),
      static_cast<int>(classify(
          R"({"type":"esp32","name":"123456789012345678901234567890123","schema":1,"board":"test-board"})")));
}

// Runs every test of this suite.
// Issue texts of the API: every enum value has its own fixed text.
void test_issue_names()
{
  TEST_ASSERT_EQUAL_STRING("none", binding_issue_name(BindingIssue::None));
  TEST_ASSERT_EQUAL_STRING("bad_target", binding_issue_name(BindingIssue::BadTarget));
  TEST_ASSERT_EQUAL_STRING("unknown_plugin", binding_issue_name(BindingIssue::UnknownPlugin));
  TEST_ASSERT_EQUAL_STRING("unknown_channel", binding_issue_name(BindingIssue::UnknownChannel));
  TEST_ASSERT_EQUAL_STRING("channel_disabled", binding_issue_name(BindingIssue::ChannelDisabled));
  TEST_ASSERT_EQUAL_STRING("kind_mismatch", binding_issue_name(BindingIssue::KindMismatch));
  TEST_ASSERT_EQUAL_STRING("ok", instance_issue_name(InstanceIssue::Ok));
  TEST_ASSERT_EQUAL_STRING("not_json", instance_issue_name(InstanceIssue::NotObject));
  TEST_ASSERT_EQUAL_STRING("invalid", instance_issue_name(InstanceIssue::Invalid));
  TEST_ASSERT_EQUAL_STRING("unknown_type", instance_issue_name(InstanceIssue::UnknownType));
  TEST_ASSERT_EQUAL_STRING("other_board", instance_issue_name(InstanceIssue::OtherBoard));
  TEST_ASSERT_EQUAL_STRING("bad_schema", instance_issue_name(InstanceIssue::BadSchema));
}

// Load states: texts, and only a lost file (not a missing one) counts as failed.
void test_config_state_names_and_failed()
{
  TEST_ASSERT_EQUAL_STRING("missing", board_config_state_name(BoardConfigState::Missing));
  TEST_ASSERT_EQUAL_STRING("ok", board_config_state_name(BoardConfigState::Loaded));
  TEST_ASSERT_EQUAL_STRING("invalid", board_config_state_name(BoardConfigState::Invalid));
  TEST_ASSERT_EQUAL_STRING("other_board", board_config_state_name(BoardConfigState::OtherBoard));
  TEST_ASSERT_EQUAL_STRING("read_error", board_config_state_name(BoardConfigState::ReadError));
  TEST_ASSERT_EQUAL_STRING("no_files", board_config_state_name(BoardConfigState::NoFiles));
  TEST_ASSERT_FALSE(config_state_failed(BoardConfigState::Missing));
  TEST_ASSERT_FALSE(config_state_failed(BoardConfigState::Loaded));
  TEST_ASSERT_TRUE(config_state_failed(BoardConfigState::Invalid));
  TEST_ASSERT_TRUE(config_state_failed(BoardConfigState::OtherBoard));
  TEST_ASSERT_TRUE(config_state_failed(BoardConfigState::ReadError));
  TEST_ASSERT_TRUE(config_state_failed(BoardConfigState::NoFiles));
}


// ---------------------------------------------------------------------------
// Output policy (like IO_MODULE_DIN_8, docs/clu-plugins.md 4.6)
// ---------------------------------------------------------------------------

// Shorthand: the action for one event.
OutputAction act(OutputEvent ev, bool held = false, bool held_level = false, bool changed = false,
                 bool seen = false, int32_t value = 0)
{
  OutputInput in;
  in.event = ev;
  in.held = held;
  in.held_level = held_level;
  in.config_changed = changed;
  in.port_seen = seen;
  in.port_value = value;
  return output_action(in);
}

// Power-up / any ESP32 restart: the output is driven off.
void test_output_power_up_off()
{
  const OutputAction a = act(OutputEvent::PowerUp);
  TEST_ASSERT_TRUE(a.drive);
  TEST_ASSERT_FALSE(a.level);
}

// Deep sleep wake-up: a held output drives its held level (on and off); a held flag without the level is off.
void test_output_deep_sleep_held_level()
{
  OutputAction a = act(OutputEvent::PowerUp, true, true);
  TEST_ASSERT_TRUE(a.drive);
  TEST_ASSERT_TRUE(a.level);
  a = act(OutputEvent::PowerUp, true, false);
  TEST_ASSERT_TRUE(a.drive);
  TEST_ASSERT_FALSE(a.level);
  a = act(OutputEvent::PowerUp, false, true);
  TEST_ASSERT_FALSE(a.level);
}

// Lua reload, req_reset, Grenton stop, CLU loss and every poll while Lua is not loaded: nothing is written.
void test_output_lua_unload_and_not_loaded_keep()
{
  TEST_ASSERT_FALSE(act(OutputEvent::LuaUnload).drive);
  TEST_ASSERT_FALSE(act(OutputEvent::LuaNotLoaded).drive);
}

// Every Lua write drives the port value, also an equal one; 0 after a reload (OnInit set(0, 0)) is off.
void test_output_lua_apply_every_write()
{
  OutputAction a = act(OutputEvent::LuaApply, false, false, false, true, 1);
  TEST_ASSERT_TRUE(a.drive);
  TEST_ASSERT_TRUE(a.level);
  a = act(OutputEvent::LuaApply, false, false, false, true, 1);
  TEST_ASSERT_TRUE(a.drive);
  TEST_ASSERT_TRUE(a.level);
  a = act(OutputEvent::LuaApply, false, false, false, true, 0);
  TEST_ASSERT_TRUE(a.drive);
  TEST_ASSERT_FALSE(a.level);
}

// An output channel no DOUT port drives is off, whatever value is passed.
void test_output_unbound_off()
{
  const OutputAction a = act(OutputEvent::LuaApply, false, false, false, false, 1);
  TEST_ASSERT_TRUE(a.drive);
  TEST_ASSERT_FALSE(a.level);
}

// Configuration change: the changed channel goes off, an unchanged one keeps its level.
void test_output_config_change_only_changed_off()
{
  OutputAction a = act(OutputEvent::ConfigChange, false, false, true);
  TEST_ASSERT_TRUE(a.drive);
  TEST_ASSERT_FALSE(a.level);
  a = act(OutputEvent::ConfigChange, false, false, false);
  TEST_ASSERT_FALSE(a.drive);
}

// What counts as a change: invert, mode, pin, availability (pin owner); an input option or threshold does not.
void test_output_config_changed_fields()
{
  Esp32Channel a;
  a.gpio = 6;
  a.v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Dout);
  Esp32Channel b = a;
  TEST_ASSERT_FALSE(output_config_changed(a, true, b, true));
  b.v[kEspFieldDebounce] = 50;
  b.v[kEspFieldLow] = 7;
  TEST_ASSERT_FALSE(output_config_changed(a, true, b, true));
  b = a;
  b.v[kEspFieldInvert] = 1;
  TEST_ASSERT_TRUE(output_config_changed(a, true, b, true));
  b = a;
  b.v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Din);
  TEST_ASSERT_TRUE(output_config_changed(a, true, b, true));
  b = a;
  b.gpio = 7;
  TEST_ASSERT_TRUE(output_config_changed(a, true, b, true));
  TEST_ASSERT_TRUE(output_config_changed(a, true, a, false));
  TEST_ASSERT_TRUE(output_config_changed(a, false, a, true));
}

// Healthy: no file, nothing configured - nothing to report (outputs have no safe state since 0.2.37).
void test_health_defaults_without_outputs_not_degraded()
{
  PluginHealthInput in;
  const PluginHealth h = plugin_health(in);
  TEST_ASSERT_FALSE(h.not_started);
  TEST_ASSERT_FALSE(h.degraded);
  TEST_ASSERT_EQUAL_UINT16(0, h.issue_count);
}

// A rejected ESP32 file or a plugin file of an unknown type: a plugin did not start (degraded).
void test_health_not_started()
{
  PluginHealthInput in;
  in.esp32_config = BoardConfigState::OtherBoard;
  PluginHealth h = plugin_health(in);
  TEST_ASSERT_TRUE(h.not_started);
  TEST_ASSERT_TRUE(h.degraded);
  TEST_ASSERT_EQUAL_UINT16(1, h.issue_count);
  in.esp32_config = BoardConfigState::Loaded;
  in.file_issues = 2;
  h = plugin_health(in);
  TEST_ASSERT_TRUE(h.not_started);
  TEST_ASSERT_EQUAL_UINT16(2, h.issue_count);
}

// Bindings, unavailable channels and the queue overflow are listed but do not degrade openClu; the
// overflow is one entry whatever its count.
void test_health_irregularities_counted_not_degraded()
{
  PluginHealthInput in;
  in.esp32_config = BoardConfigState::Loaded;
  in.binding_issues = 3;
  in.unavailable = 1;
  in.input_overflow = 57;
  const PluginHealth h = plugin_health(in);
  TEST_ASSERT_FALSE(h.not_started);
  TEST_ASSERT_FALSE(h.degraded);
  TEST_ASSERT_EQUAL_UINT16(5, h.issue_count);
}

// Every source together: the count adds up and saturates at the type limit.
void test_health_count_sum_and_saturation()
{
  PluginHealthInput in;
  in.esp32_config = BoardConfigState::Invalid;
  in.file_issues = 1;
  in.unavailable = 1;
  in.binding_issues = 1;
  in.input_overflow = 1;
  TEST_ASSERT_EQUAL_UINT16(5, plugin_health(in).issue_count);
  in.binding_issues = UINT16_MAX;
  TEST_ASSERT_EQUAL_UINT16(UINT16_MAX, plugin_health(in).issue_count);
}

// A voltage channel without ADC calibration is one irregularity each: level "warn", not degraded; "err" only for a
// plugin that did not start; "ok" without irregularities.
void test_health_adc_error_warn()
{
  PluginHealthInput in;
  TEST_ASSERT_EQUAL_STRING("ok", plugin_health_level(plugin_health(in)));
  in.adc_errors = 2;
  const PluginHealth h = plugin_health(in);
  TEST_ASSERT_EQUAL_UINT16(2, h.issue_count);
  TEST_ASSERT_FALSE(h.degraded);
  TEST_ASSERT_EQUAL_STRING("warn", plugin_health_level(h));
  in.esp32_config = BoardConfigState::Invalid;
  TEST_ASSERT_EQUAL_STRING("err", plugin_health_level(plugin_health(in)));
}

// An expander fault (no_ack, a conflict, an own bus that did not start) is one irregularity each: "warn", not
// degraded (the other plugins keep working).
void test_health_expander_fault_warn()
{
  PluginHealthInput in;
  in.expander_faults = 3;
  const PluginHealth h = plugin_health(in);
  TEST_ASSERT_EQUAL_UINT16(3, h.issue_count);
  TEST_ASSERT_FALSE(h.degraded);
  TEST_ASSERT_EQUAL_STRING("warn", plugin_health_level(h));
}

// Stub of the module catalogue for the factory inputs: the ports named din* are inputs.
bool din_ports_are_inputs(const char *, const char *port)
{
  return port != nullptr && std::strncmp(port, "din", 3) == 0;
}

// Mode of channel `id` of `cfg` (the channel must exist).
Esp32Mode mode_of(const Esp32Config &cfg, const char *id)
{
  const int ch = esp32_find_channel(cfg, id);
  TEST_ASSERT_TRUE(ch >= 0);
  return esp32_mode(cfg.ch[ch]);
}

// Z-717: on the KC868-A8 (locked set with factory_inputs) the factory ESP32 configuration puts the channels of the
// DIGITAL_INPUT_MINI_FM bindings (GPIO13, GPIO32) into mode din; the other free inputs stay off.  Without the spec
// field nothing changes.
void test_factory_inputs_of_fixed_set()
{
  using namespace board_spec::kc868_a8;
  Esp32Config cfg;
  esp32_config_defaults(kSpec.pins, kSpec.pin_count, kSpec.functions, kSpec.function_count, cfg);
  TEST_ASSERT_TRUE(kSpec.module_set.factory_inputs);
  TEST_ASSERT_EQUAL_UINT8(2, esp32_enable_fixed_inputs(cfg, kSpec.module_set, &din_ports_are_inputs));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Din), static_cast<int>(mode_of(cfg, "gpio13")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Din), static_cast<int>(mode_of(cfg, "gpio32")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Off), static_cast<int>(mode_of(cfg, "gpio33")));
  board_model::ModuleSet off = kSpec.module_set;
  off.factory_inputs = false;
  Esp32Config plain;
  esp32_config_defaults(kSpec.pins, kSpec.pin_count, kSpec.functions, kSpec.function_count, plain);
  TEST_ASSERT_EQUAL_UINT8(0, esp32_enable_fixed_inputs(plain, off, &din_ports_are_inputs));
  TEST_ASSERT_EQUAL_UINT8(0, esp32_enable_fixed_inputs(plain, kSpec.module_set, nullptr));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Off), static_cast<int>(mode_of(plain, "gpio13")));
}

// Invert flag of channel `id` of `cfg` (the channel must exist).
int32_t invert_of(const Esp32Config &cfg, const char *id)
{
  const int ch = esp32_find_channel(cfg, id);
  TEST_ASSERT_TRUE(ch >= 0);
  return cfg.ch[ch].v[kEspFieldInvert];
}

// Z-794: a factory input on a pin with kCapActiveLow starts inverted, one without the flag does not; without the pin
// table nothing is inverted.
void test_factory_inputs_active_low_inverted()
{
  const board_model::BoardPin pins[] = {
    { 16, board_model::Role::None, static_cast<board_model::PinCap>(board_model::kCapDin | board_model::kCapActiveLow),
      false, "DI1", "" },
    { 17, board_model::Role::None, board_model::kCapDin, false, "DI2", "" },
  };
  const board_model::FixedBinding binds[] = { { "din0", "esp32/gpio16" }, { "din1", "esp32/gpio17" } };
  const board_model::FixedModule mods[] = { { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", binds, 2 } };
  const board_model::ModuleSet set{ mods, 1, false, true, true };
  Esp32Config cfg;
  esp32_config_defaults(pins, 2, nullptr, 0, cfg);
  TEST_ASSERT_EQUAL_UINT8(2, esp32_enable_fixed_inputs(cfg, set, &din_ports_are_inputs, pins, 2));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Din), static_cast<int>(mode_of(cfg, "gpio16")));
  TEST_ASSERT_EQUAL_INT32(1, invert_of(cfg, "gpio16"));
  TEST_ASSERT_EQUAL_INT32(0, invert_of(cfg, "gpio17"));
  Esp32Config plain;
  esp32_config_defaults(pins, 2, nullptr, 0, plain);
  TEST_ASSERT_EQUAL_UINT8(2, esp32_enable_fixed_inputs(plain, set, &din_ports_are_inputs));
  TEST_ASSERT_EQUAL_INT32(0, invert_of(plain, "gpio16"));
}

// Z-794: the channels of locked bindings take their wired mode (din with the factory invert on an active-low input,
// dout without invert on an output) and a client config with another mode or invert is refused with Locked on that
// channel and option; an unlocked binding stays free.
void test_locked_channels()
{
  const board_model::BoardPin pins[] = {
    { 16, board_model::Role::None, static_cast<board_model::PinCap>(board_model::kCapDin | board_model::kCapActiveLow),
      false, "DI1", "" },
    { 18, board_model::Role::None, static_cast<board_model::PinCap>(board_model::kCapDin | board_model::kCapDout),
      false, "P6", "" },
    { 40, board_model::Role::None, board_model::kCapDout, false, "K1", "" },
  };
  const board_model::FixedBinding binds[] = { { "din0", "esp32/gpio16", true }, { "dout0", "esp32/gpio40", true },
                                              { "din1", "esp32/gpio18" } };
  const board_model::FixedModule mods[] = { { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", binds, 3 } };
  const board_model::ModuleSet set{ mods, 1, false, true, true };
  Esp32Config cfg;
  esp32_config_defaults(pins, 3, nullptr, 0, cfg);
  TEST_ASSERT_EQUAL_UINT8(2, esp32_apply_locked(cfg, set, &din_ports_are_inputs, pins, 3));
  TEST_ASSERT_EQUAL_UINT8(0, esp32_apply_locked(cfg, set, &din_ports_are_inputs, pins, 3));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Din), static_cast<int>(mode_of(cfg, "gpio16")));
  TEST_ASSERT_EQUAL_INT32(1, invert_of(cfg, "gpio16"));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Dout), static_cast<int>(mode_of(cfg, "gpio40")));
  TEST_ASSERT_EQUAL_INT32(0, invert_of(cfg, "gpio40"));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Off), static_cast<int>(mode_of(cfg, "gpio18")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok),
                        static_cast<int>(esp32_check_locked(cfg, set, &din_ports_are_inputs, pins, 3).error));
  // The unlocked channel may change.
  cfg.ch[esp32_find_channel(cfg, "gpio18")].v[kEspFieldInvert] = 1;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok),
                        static_cast<int>(esp32_check_locked(cfg, set, &din_ports_are_inputs, pins, 3).error));
  Esp32Config bad = cfg;
  bad.ch[esp32_find_channel(bad, "gpio40")].v[kEspFieldMode] = static_cast<int32_t>(Esp32Mode::Off);
  Esp32ConfigResult r = esp32_check_locked(bad, set, &din_ports_are_inputs, pins, 3);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Locked), static_cast<int>(r.error));
  char field[48];
  TEST_ASSERT_EQUAL_STRING("kanał jest na stałe podpięty do modułu płytki – "
                           "nie można zmienić jego ustawień",
                           esp32_config_error_text(r, bad, field, sizeof field));
  TEST_ASSERT_EQUAL_STRING("channels.gpio40.mode", field);
  bad = cfg;
  bad.ch[esp32_find_channel(bad, "gpio16")].v[kEspFieldInvert] = 0;
  r = esp32_check_locked(bad, set, &din_ports_are_inputs, pins, 3);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Locked), static_cast<int>(r.error));
  esp32_config_error_text(r, bad, field, sizeof field);
  TEST_ASSERT_EQUAL_STRING("channels.gpio16.invert", field);
  // Without the catalogue callback nothing is locked.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok),
                        static_cast<int>(esp32_check_locked(bad, set, nullptr, pins, 3).error));
  TEST_ASSERT_EQUAL_UINT8(0, esp32_apply_locked(bad, set, nullptr, pins, 3));
}

// An irregular esp32.json (invalid content, another board, unknown schema) leaves the factory configuration with the
// locked channels in their wired mode while the parse result still reports the irregularity; a valid file is kept.
void test_esp32_load_result_keeps_locked_io()
{
  const board_model::FixedBinding binds[] = { { "din0", "esp32/gpio6", true }, { "dout0", "esp32/gpio7", true } };
  const board_model::FixedModule mods[] = { { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", binds, 2 } };
  const board_model::ModuleSet set{ mods, 1, false, true, true };
  const char *const bad[] = {
    R"({"type":"esp32","name":"E","schema":1,"board":"test-board","channels":{"gpio6":{"mode":"bogus"}}})",
    R"({"type":"esp32","name":"E","schema":1,"board":"other-board","channels":{}})",
    R"({"type":"esp32","name":"E","schema":99,"board":"test-board","channels":{}})",
  };
  for (const char *json : bad)
  {
    Esp32Config cfg;
    const Esp32ConfigResult r = parse(json, cfg);
    TEST_ASSERT_NOT_EQUAL(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(r.error));
    TEST_ASSERT_TRUE(esp32_load_result(r, kPins, kPinCount, kFns, kFnCount, set, &din_ports_are_inputs, cfg));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Din), static_cast<int>(mode_of(cfg, "gpio6")));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Dout), static_cast<int>(mode_of(cfg, "gpio7")));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Off), static_cast<int>(mode_of(cfg, "gpio8")));
  }
  Esp32Config ok;
  const Esp32ConfigResult r = parse(R"({"type":"esp32","name":"E","schema":1,"board":"test-board",)"
                                    R"("channels":{"gpio8":{"mode":"din"}}})", ok);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok), static_cast<int>(r.error));
  TEST_ASSERT_FALSE(esp32_load_result(r, kPins, kPinCount, kFns, kFnCount, set, &din_ports_are_inputs, ok));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Din), static_cast<int>(mode_of(ok, "gpio8")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Off), static_cast<int>(mode_of(ok, "gpio6")));
}

// Op. 2026-11-10: pull-up and debounce of a locked channel are refused by the check when they differ from the
// factory values and reset by apply; the same options on an unlocked channel stay free.
void test_locked_channel_pullup_debounce()
{
  const board_model::BoardPin pins[] = {
    { 16, board_model::Role::None, board_model::kCapDin, false, "DI1", "" },
    { 18, board_model::Role::None, board_model::kCapDin, false, "P6", "" },
  };
  const board_model::FixedBinding binds[] = { { "din0", "esp32/gpio16", true }, { "din1", "esp32/gpio18" } };
  const board_model::FixedModule mods[] = { { "IO_MODULE_DIN_8", "IO_MODULE_DIN_8", binds, 2 } };
  const board_model::ModuleSet set{ mods, 1, false, true, true };
  Esp32Config cfg;
  esp32_config_defaults(pins, 2, nullptr, 0, cfg);
  esp32_apply_locked(cfg, set, &din_ports_are_inputs, pins, 2);
  const int locked = esp32_find_channel(cfg, "gpio16");
  const int free_ch = esp32_find_channel(cfg, "gpio18");
  cfg.ch[free_ch].v[kEspFieldPullup] = 0;
  cfg.ch[free_ch].v[kEspFieldDebounce] = 50;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok),
                        static_cast<int>(esp32_check_locked(cfg, set, &din_ports_are_inputs, pins, 2).error));
  Esp32Config bad = cfg;
  bad.ch[locked].v[kEspFieldPullup] = 0;
  Esp32ConfigResult r = esp32_check_locked(bad, set, &din_ports_are_inputs, pins, 2);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Locked), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_UINT8(kEspFieldPullup, r.field);
  bad.ch[locked].v[kEspFieldDebounce] = 50;
  TEST_ASSERT_EQUAL_UINT8(kEspFieldPullup, esp32_check_locked(bad, set, &din_ports_are_inputs, pins, 2).field);
  bad.ch[locked].v[kEspFieldPullup] = 1;
  r = esp32_check_locked(bad, set, &din_ports_are_inputs, pins, 2);
  TEST_ASSERT_EQUAL_UINT8(kEspFieldDebounce, r.field);
  bad.ch[locked].v[kEspFieldPullup] = 0;
  TEST_ASSERT_EQUAL_UINT8(1, esp32_apply_locked(bad, set, &din_ports_are_inputs, pins, 2));
  TEST_ASSERT_EQUAL_INT32(1, bad.ch[locked].v[kEspFieldPullup]);
  TEST_ASSERT_EQUAL_INT32(0, bad.ch[locked].v[kEspFieldDebounce]);
  TEST_ASSERT_EQUAL_INT32(0, bad.ch[free_ch].v[kEspFieldPullup]);
  TEST_ASSERT_EQUAL_INT32(50, bad.ch[free_ch].v[kEspFieldDebounce]);
}

// KC868-A8 locked set (op. 2026-11-09, Z-936): every binding of a locked set is locked, so the mini inputs GPIO13
// and GPIO32 (no FixedBinding::locked flag) keep the din mode; a channel the set does not name is free.
void test_esp32_a8_mini_channel_locked()
{
  const board_model::ModuleSet &set = board_spec::kc868_a8::kSpec.module_set;
  Esp32Channel ch13;
  ch13.gpio = 13;
  std::snprintf(ch13.id, sizeof ch13.id, "gpio13");
  Esp32Mode mode = Esp32Mode::Off;
  bool invert = true;
  TEST_ASSERT_TRUE(esp32_locked_channel(set, &din_ports_are_inputs, nullptr, 0, ch13, mode, invert));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Din), static_cast<int>(mode));
  TEST_ASSERT_FALSE(invert);
  Esp32Channel ch32;
  ch32.gpio = 32;
  std::snprintf(ch32.id, sizeof ch32.id, "gpio32");
  TEST_ASSERT_TRUE(esp32_locked_channel(set, &din_ports_are_inputs, nullptr, 0, ch32, mode, invert));
  Esp32Channel ch33;
  ch33.gpio = 33;
  std::snprintf(ch33.id, sizeof ch33.id, "gpio33");
  TEST_ASSERT_FALSE(esp32_locked_channel(set, &din_ports_are_inputs, nullptr, 0, ch33, mode, invert));
}

// The KC868-A2v3 factory ESP32 configuration (Z-794): DI1/DI2 (GPIO16/17) din inverted, K1/K2 (GPIO40/39) dout not
// inverted, every other channel off; the result passes the lock check.  The native build has 8 channels (the board
// build 12), so the table is the spec's pins 4 and 16, 17, 39, 40 with their spec caps.
void test_kc868_a2v3_factory_channels()
{
  const board_model::BoardSpec &spec = board_spec::kc868_a2v3::kSpec;
  board_model::BoardPin pins[5] = {};
  uint8_t n = 0;
  for (uint8_t i = 0; i < spec.pin_count; ++i)
  {
    const uint8_t g = spec.pins[i].gpio;
    if (g == 4 || g == 16 || g == 17 || g == 39 || g == 40)
    {
      pins[n++] = spec.pins[i];
    }
  }
  TEST_ASSERT_EQUAL_UINT8(5, n);
  Esp32Config cfg;
  esp32_config_defaults(pins, n, nullptr, 0, cfg);
  TEST_ASSERT_EQUAL_UINT8(2, esp32_enable_fixed_inputs(cfg, spec.module_set, &din_ports_are_inputs, pins, n));
  TEST_ASSERT_EQUAL_UINT8(2, esp32_apply_locked(cfg, spec.module_set, &din_ports_are_inputs, pins, n));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Din), static_cast<int>(mode_of(cfg, "gpio16")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Din), static_cast<int>(mode_of(cfg, "gpio17")));
  TEST_ASSERT_EQUAL_INT32(1, invert_of(cfg, "gpio16"));
  TEST_ASSERT_EQUAL_INT32(1, invert_of(cfg, "gpio17"));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Dout), static_cast<int>(mode_of(cfg, "gpio40")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Dout), static_cast<int>(mode_of(cfg, "gpio39")));
  TEST_ASSERT_EQUAL_INT32(0, invert_of(cfg, "gpio40"));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32Mode::Off), static_cast<int>(mode_of(cfg, "gpio4")));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Esp32ConfigError::Ok),
                        static_cast<int>(
                            esp32_check_locked(cfg, spec.module_set, &din_ports_are_inputs, pins, n).error));
}

// esp32_config_fill gives the document esp32_config_write serialises (Z-743: the backup writes it into its reply).
void test_esp32_config_fill_matches_write()
{
  Esp32Config cfg;
  JsonDocument scratch;
  char text[512] = {};
  const std::size_t n = esp32_config_write(cfg, kBoard, scratch, text, sizeof text);
  TEST_ASSERT_TRUE(n > 0);
  JsonDocument filled;
  esp32_config_fill(cfg, kBoard, filled);
  char again[512] = {};
  TEST_ASSERT_EQUAL_UINT(n, serializeJson(filled, again, sizeof again));
  TEST_ASSERT_EQUAL_STRING(text, again);
  // No buffer, no room, one byte too little: nothing written.
  TEST_ASSERT_EQUAL_UINT(0, esp32_config_write(cfg, kBoard, scratch, nullptr, sizeof text));
  TEST_ASSERT_EQUAL_UINT(0, esp32_config_write(cfg, kBoard, scratch, text, 0));
  TEST_ASSERT_EQUAL_UINT(0, esp32_config_write(cfg, kBoard, scratch, text, n));
}

// Runs every test of this suite.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_binding_kind_table);
  RUN_TEST(test_binding_analog_to_input_through_threshold);
  RUN_TEST(test_binding_input_and_output_channels);
  RUN_TEST(test_binding_missing_channel_is_issue);
  RUN_TEST(test_binding_disabled_channel_is_issue);
  RUN_TEST(test_binding_empty_and_screen_targets);
  RUN_TEST(test_target_names_channel_exact);
  RUN_TEST(test_field_visible_when_on_config);
  RUN_TEST(test_field_visible_unknown_condition_field_hidden);
  RUN_TEST(test_parse_fields_hidden_value_ignored);
  RUN_TEST(test_parse_fields_rejects_and_keeps_values);
  RUN_TEST(test_field_specs_to_json_description);
  RUN_TEST(test_field_visible_chain);
  RUN_TEST(test_esp32_value_channel_round_trip);
  RUN_TEST(test_esp32_defaults_from_board);
  RUN_TEST(test_esp32_parse_ok);
  RUN_TEST(test_esp32_legacy_safe_key_dropped);
  RUN_TEST(test_esp32_mode_outside_caps_rejected);
  RUN_TEST(test_esp32_config_fill_matches_write);
  RUN_TEST(test_esp32_boot_pin_as_output_rejected);
  RUN_TEST(test_esp32_ranges);
  RUN_TEST(test_esp32_threshold_order);
  RUN_TEST(test_esp32_other_board_type_and_channel);
  RUN_TEST(test_esp32_function_pin_depends_on_mode);
  RUN_TEST(test_esp32_rejected_leaves_defaults);
  RUN_TEST(test_esp32_write_exact_and_round_trip);
  RUN_TEST(test_esp32_write_capacity_boundary);
  RUN_TEST(test_esp32_debounce_migration);
  RUN_TEST(test_esp32_error_text_and_field);
  RUN_TEST(test_esp32_error_text_every_code);
  RUN_TEST(test_esp32_allowed_modes);
  RUN_TEST(test_instance_unknown_type_is_issue);
  RUN_TEST(test_instance_classify_other_cases);
  RUN_TEST(test_issue_names);
  RUN_TEST(test_config_state_names_and_failed);
  RUN_TEST(test_output_power_up_off);
  RUN_TEST(test_output_deep_sleep_held_level);
  RUN_TEST(test_output_lua_unload_and_not_loaded_keep);
  RUN_TEST(test_output_lua_apply_every_write);
  RUN_TEST(test_output_unbound_off);
  RUN_TEST(test_output_config_change_only_changed_off);
  RUN_TEST(test_output_config_changed_fields);
  RUN_TEST(test_health_defaults_without_outputs_not_degraded);
  RUN_TEST(test_health_not_started);
  RUN_TEST(test_health_irregularities_counted_not_degraded);
  RUN_TEST(test_health_count_sum_and_saturation);
  RUN_TEST(test_health_adc_error_warn);
  RUN_TEST(test_health_expander_fault_warn);
  RUN_TEST(test_factory_inputs_of_fixed_set);
  RUN_TEST(test_factory_inputs_active_low_inverted);
  RUN_TEST(test_locked_channels);
  RUN_TEST(test_locked_channel_pullup_debounce);
  RUN_TEST(test_esp32_load_result_keeps_locked_io);
  RUN_TEST(test_esp32_a8_mini_channel_locked);
  RUN_TEST(test_kc868_a2v3_factory_channels);
  RUN_TEST(test_analog_channel_absent_without_ain);
  RUN_TEST(test_analog_channel_first_ain_found);
  RUN_TEST(test_analog_channel_ignored_with_adc);
  return UNITY_END();
}
