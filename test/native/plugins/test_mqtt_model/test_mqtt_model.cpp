// Purpose: host tests of the MQTT plugin logic of lib/plugins/mqtt_model (docs/clu-plugins.md 12), run on the PC:
// pio test -e native.  Covers topics, prefix, client id and field path, the default topics,
// the channel file (parse, limits, write and read back), payload decoding (every accepted literal, JSON field
// paths, invalid payloads, number ranges per port kind), the no-data timeout, publish on change and the
// payload text, the client life cycle, error classification, bindings and the dashboard level; since
// 0.1.255 the channel name, type and pause, generated ids, output JSON, the largest file, the
// configuration diff and the reverse binding lookup; since 0.1.257 the newly paused channel of the diff and
// the connection reports of an input channel bound to a 1-Wire sensor (timeout, return, pause, Lua load).
#include <unity.h>

#include <ArduinoJson.h>

#include <cstdio>
#include <limits>
#include <cstring>

#include "board_types.h"
#include "bsp/boards/esp32s3_devkit/board_spec.h"
#include "bsp/boards/kc868_a8/board_spec.h"
#include "bsp/boards/waveshare_s3_lcd43/board_spec.h"
#include "channel_binding.h"
#include "mqtt_config.h"
#include "mqtt_payload.h"
#include "mqtt_runtime.h"
#include "mqtt_text.h"

using namespace mqtt_model;
// The connection reports of a sensor object are shared with the 1-Wire bus plugin (lib/plugins/onewire_model).
using onewire_model::sensor_replay;
using onewire_model::sensor_reset;
using onewire_model::sensor_value_report;
using onewire_model::sensor_value_sent;

void setUp() {}
void tearDown() {}

namespace
{

constexpr char kBoard[] = "test-board";
constexpr Limits kLimits{4, 32, 16};
constexpr std::size_t kPayloadMax = 64;

// Ranges of the catalogue (grenton_devices value_info).
constexpr Range kOneWire{-55, 125};
constexpr Range kPanelTemp{0, 45};
constexpr Range kPanelLight{0, 100};
constexpr Range kAnalogIn{0, 10};

// Work copy for parse_config (7 KB: static, not on the test stack).
Config g_cfg;

// Decodes a NUL-terminated payload.
DecodeError dec(const char *payload, const char *field, Target target, Range range, Decoded &out)
{
  return decode_payload(payload, std::strlen(payload), field, target, range, kPayloadMax, nullptr, out);
}

// Binary decode of a bare payload; `ok` false when it was rejected.
bool bin(const char *payload, bool &ok)
{
  Decoded d;
  ok = dec(payload, "", Target::Binary, {}, d) == DecodeError::Ok;
  return d.binary;
}

// Parses `json` into g_cfg.
ConfigResult parse(const char *json)
{
  JsonDocument doc;
  deserializeJson(doc, json);
  return parse_config(doc.as<JsonVariantConst>(), kBoard, kLimits, g_cfg);
}

} // namespace

// --- Topics and names ---

// Checks: data_kind at the alarm gateway limits (payload 1024/1025 B, topic 172/173 B), a fragmented message, a later
// part, an empty topic and a negative length.
void test_data_kind()
{
  TEST_ASSERT_EQUAL(static_cast<int>(DataKind::Data), static_cast<int>(data_kind(172, 1024, 1024, 0, 172, 1024)));
  TEST_ASSERT_EQUAL(static_cast<int>(DataKind::Oversize),
                    static_cast<int>(data_kind(172, 1025, 1025, 0, 172, 1024)));
  TEST_ASSERT_EQUAL(static_cast<int>(DataKind::Oversize),
                    static_cast<int>(data_kind(173, 10, 10, 0, 172, 1024)));
  TEST_ASSERT_EQUAL(static_cast<int>(DataKind::Oversize),
                    static_cast<int>(data_kind(20, 500, 1500, 0, 172, 1024)));
  TEST_ASSERT_EQUAL(static_cast<int>(DataKind::Continuation),
                    static_cast<int>(data_kind(0, 500, 1500, 500, 172, 1024)));
  TEST_ASSERT_EQUAL(static_cast<int>(DataKind::Oversize), static_cast<int>(data_kind(0, 1, 1, 0, 172, 1024)));
  TEST_ASSERT_EQUAL(static_cast<int>(DataKind::Oversize), static_cast<int>(data_kind(5, -1, -1, 0, 172, 1024)));
  TEST_ASSERT_EQUAL(static_cast<int>(DataKind::Data), static_cast<int>(data_kind(5, 0, 0, 0, 172, 1024)));
}

// Checks: the alarm gateway filters under <P>, their count with and without scenes, an empty prefix and a buffer one
// byte too small.
void test_gate_filters()
{
  char out[32];
  TEST_ASSERT_EQUAL_size_t(3u, gate_filter_count(false));
  TEST_ASSERT_EQUAL_size_t(4u, gate_filter_count(true));
  TEST_ASSERT_TRUE(gate_filter(out, sizeof out, "hub", GateFilter::System));
  TEST_ASSERT_EQUAL_STRING("hub/system/tx", out);
  TEST_ASSERT_TRUE(gate_filter(out, sizeof out, "hub", GateFilter::Devices));
  TEST_ASSERT_EQUAL_STRING("hub/devices/+/tx", out);
  TEST_ASSERT_TRUE(gate_filter(out, sizeof out, "hub", GateFilter::Alarms));
  TEST_ASSERT_EQUAL_STRING("hub/alarms/#", out);
  TEST_ASSERT_TRUE(gate_filter(out, sizeof out, "/a/b", GateFilter::Scenes));
  TEST_ASSERT_EQUAL_STRING("/a/b/scenes/#", out);
  TEST_ASSERT_FALSE(gate_filter(out, sizeof out, "", GateFilter::System));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_TRUE(gate_filter(out, 14, "hub", GateFilter::System));
  TEST_ASSERT_FALSE(gate_filter(out, 13, "hub", GateFilter::System));
  TEST_ASSERT_EQUAL_STRING("", out);
}

// Checks: gate_subscription_changed on the prefix text, the scenes switch and null texts.
void test_gate_subscription_changed()
{
  TEST_ASSERT_FALSE(gate_subscription_changed("hub", false, "hub", false));
  TEST_ASSERT_TRUE(gate_subscription_changed("hub", false, "hub2", false));
  TEST_ASSERT_TRUE(gate_subscription_changed("hub", false, "hub", true));
  TEST_ASSERT_TRUE(gate_subscription_changed("", false, "hub", false));
  TEST_ASSERT_FALSE(gate_subscription_changed(nullptr, true, "", true));
}

// R-6: nothing queued; a command of the current connection is sent; one of an earlier connection (also across the
// generation counter's wrap) is dropped.
void test_outbox_take()
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(OutboxTake::None), static_cast<int>(outbox_take(0, 3, 3)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(OutboxTake::Send), static_cast<int>(outbox_take(1, 3, 3)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(OutboxTake::Drop), static_cast<int>(outbox_take(1, 2, 3)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(OutboxTake::Drop), static_cast<int>(outbox_take(16, 0xFFFFFFFFu, 0)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(OutboxTake::Send), static_cast<int>(outbox_take(16, 0, 0)));
}

// Checks: outbox_post_check at the topic (172/173) and payload (128/129) limits, an empty topic, not connected, and
// the room (15 and 16 of 16 taken).
void test_outbox_post_check()
{
  TEST_ASSERT_EQUAL(static_cast<int>(OutboxPost::Ok),
                    static_cast<int>(outbox_post_check(172, 128, 172, 128, true, 15, 16)));
  TEST_ASSERT_EQUAL(static_cast<int>(OutboxPost::TooLong),
                    static_cast<int>(outbox_post_check(173, 1, 172, 128, true, 0, 16)));
  TEST_ASSERT_EQUAL(static_cast<int>(OutboxPost::TooLong),
                    static_cast<int>(outbox_post_check(10, 129, 172, 128, true, 0, 16)));
  TEST_ASSERT_EQUAL(static_cast<int>(OutboxPost::TooLong),
                    static_cast<int>(outbox_post_check(0, 1, 172, 128, true, 0, 16)));
  TEST_ASSERT_EQUAL(static_cast<int>(OutboxPost::NotConnected),
                    static_cast<int>(outbox_post_check(10, 1, 172, 128, false, 0, 16)));
  TEST_ASSERT_EQUAL(static_cast<int>(OutboxPost::Full),
                    static_cast<int>(outbox_post_check(10, 1, 172, 128, true, 16, 16)));
  TEST_ASSERT_EQUAL(static_cast<int>(OutboxPost::Ok),
                    static_cast<int>(outbox_post_check(10, 0, 172, 128, true, 0, 16)));
}

// Checks: prefixes_overlap: equal prefixes and topic-level prefixes overlap, a longer last level does not, empty never.
void test_prefixes_overlap()
{
  TEST_ASSERT_TRUE(prefixes_overlap("a/b", "a/b"));
  TEST_ASSERT_TRUE(prefixes_overlap("a/b", "a/b/c"));
  TEST_ASSERT_TRUE(prefixes_overlap("a/b/c", "a/b"));
  TEST_ASSERT_TRUE(prefixes_overlap("/x", "/x/y"));
  TEST_ASSERT_FALSE(prefixes_overlap("a/b", "a/bc"));
  TEST_ASSERT_FALSE(prefixes_overlap("a/bc", "a/b"));
  TEST_ASSERT_FALSE(prefixes_overlap("a/b", "x/b"));
  TEST_ASSERT_FALSE(prefixes_overlap("", "a"));
  TEST_ASSERT_FALSE(prefixes_overlap("a", ""));
  TEST_ASSERT_FALSE(prefixes_overlap(nullptr, "a"));
  TEST_ASSERT_FALSE(prefixes_overlap("a", nullptr));
}

// Checks: the settings prefix rule (prefix_valid): a leading '/' is allowed since 0.5.8 (operator 2026-10-19), every
// empty level after it, a trailing '/', "/" alone, wildcards, spaces and non-ASCII are refused.
void test_prefix_rules()
{
  TEST_ASSERT_TRUE(prefix_valid("/kc868", 32));
  TEST_ASSERT_TRUE(prefix_valid("/a/b", 32));
  TEST_ASSERT_FALSE(prefix_valid("/", 32));
  TEST_ASSERT_FALSE(prefix_valid("//a", 32));
  TEST_ASSERT_FALSE(prefix_valid("/a/", 32));
  TEST_ASSERT_TRUE(prefix_valid("grenton/panel/1/din0/set", 32));
  TEST_ASSERT_TRUE(prefix_valid("a", 1));
  TEST_ASSERT_FALSE(prefix_valid("ab", 1));
  TEST_ASSERT_FALSE(prefix_valid("", 32));
  TEST_ASSERT_FALSE(prefix_valid("a/+/b", 32));
  TEST_ASSERT_FALSE(prefix_valid("a/#", 32));
  TEST_ASSERT_FALSE(prefix_valid("a b", 32));
  TEST_ASSERT_FALSE(prefix_valid("a/", 32));
  TEST_ASSERT_FALSE(prefix_valid("a//b", 32));
  TEST_ASSERT_FALSE(prefix_valid("a\tb", 32));
  TEST_ASSERT_FALSE(prefix_valid("zażółć", 32));
}

// Checks: one trailing '/' is collapsed (prefix_normalize); "/" alone, "a//" and a prefix without one stay.
void test_prefix_normalize()
{
  char a[] = "/kc868/";
  TEST_ASSERT_TRUE(prefix_normalize(a));
  TEST_ASSERT_EQUAL_STRING("/kc868", a);
  TEST_ASSERT_FALSE(prefix_normalize(a));
  TEST_ASSERT_EQUAL_STRING("/kc868", a);
  char one[] = "/";
  TEST_ASSERT_FALSE(prefix_normalize(one));
  TEST_ASSERT_EQUAL_STRING("/", one);
  char two[] = "a//";
  TEST_ASSERT_FALSE(prefix_normalize(two));
  TEST_ASSERT_EQUAL_STRING("a//", two);
  char empty[] = "";
  TEST_ASSERT_FALSE(prefix_normalize(empty));
  char b[] = "b/";
  TEST_ASSERT_TRUE(prefix_normalize(b));
  TEST_ASSERT_EQUAL_STRING("b", b);
  TEST_ASSERT_FALSE(prefix_normalize(nullptr));
}

// Asserts the reason topic_check() gives for `topic` with the maximum `max_len`.
void expect_topic(TopicError expected, const char *topic, std::size_t max_len = 96)
{
  TEST_ASSERT_EQUAL_UINT8_MESSAGE(static_cast<uint8_t>(expected), static_cast<uint8_t>(topic_check(topic, max_len)),
                                  topic);
}

// Checks: channel topics accept everything MQTT 3.1.1 allows in an exact topic.
void test_topic_accepts_mqtt_311_topics()
{
  expect_topic(TopicError::Ok, "/kc868/temps/28b4c73bb222074a");
  expect_topic(TopicError::Ok, "a//b");
  expect_topic(TopicError::Ok, "/");
  expect_topic(TopicError::Ok, "a/");
  expect_topic(TopicError::Ok, "a b");
  expect_topic(TopicError::Ok, "dom/łazienka/żółć/ĄĘ");
  expect_topic(TopicError::Ok, "grenton/panel/1/din0/set");
  expect_topic(TopicError::Ok, "$SYS/x");
  expect_topic(TopicError::Ok, "a\x7E");                // '~', last printable ASCII
  expect_topic(TopicError::Ok, "a\xC2\xA0");            // U+00A0, first code point after C1
  expect_topic(TopicError::Ok, "\xE0\xA0\x80");         // U+0800, smallest 3-byte form
  expect_topic(TopicError::Ok, "\xED\x9F\xBF");         // U+D7FF, just below the surrogates
  expect_topic(TopicError::Ok, "\xEF\xBF\xBF");         // U+FFFF
  expect_topic(TopicError::Ok, "\xF0\x90\x80\x80");     // U+10000, smallest 4-byte form
  expect_topic(TopicError::Ok, "\xF4\x8F\xBF\xBF");     // U+10FFFF, the last code point
  TEST_ASSERT_TRUE(topic_valid("/kc868/temps/28b4c73bb222074a", 96));
}

// Checks: wildcards, control characters and the empty topic are refused with their reason.
void test_topic_rejects_wildcards_and_controls()
{
  expect_topic(TopicError::Empty, "");
  expect_topic(TopicError::Empty, nullptr);
  expect_topic(TopicError::Wildcard, "+");
  expect_topic(TopicError::Wildcard, "#");
  expect_topic(TopicError::Wildcard, "a/+/b");
  expect_topic(TopicError::Wildcard, "a/#");
  expect_topic(TopicError::Control, "a\x1F");
  expect_topic(TopicError::Control, "a\tb");
  expect_topic(TopicError::Control, "a\x7F");
  expect_topic(TopicError::Control, "a\xC2\x80");  // U+0080, first C1 control
  expect_topic(TopicError::Control, "a\xC2\x9F");  // U+009F, last C1 control
  // U+0000 written as a byte ends the C string; the only other form is the overlong C0 80.
  const char nul[] = {'a', '\0', 'b', '\0'};
  expect_topic(TopicError::Ok, nul);
  expect_topic(TopicError::BadUtf8, "a\xC0\x80");
  TEST_ASSERT_FALSE(topic_valid("a/+/b", 96));
}

// Checks: malformed UTF-8 is refused.
void test_topic_rejects_bad_utf8()
{
  expect_topic(TopicError::BadUtf8, "\xC1\xBF");         // overlong 2-byte
  expect_topic(TopicError::BadUtf8, "\xE0\x9F\xBF");     // overlong 3-byte
  expect_topic(TopicError::BadUtf8, "\xF0\x8F\xBF\xBF"); // overlong 4-byte
  expect_topic(TopicError::BadUtf8, "\xED\xA0\x80");     // U+D800 surrogate
  expect_topic(TopicError::BadUtf8, "\xED\xBF\xBF");     // U+DFFF surrogate
  expect_topic(TopicError::BadUtf8, "\xF4\x90\x80\x80"); // U+110000
  expect_topic(TopicError::BadUtf8, "\xF5\x80\x80\x80"); // lead byte above F4
  expect_topic(TopicError::BadUtf8, "a\xC5");            // truncated at the end
  expect_topic(TopicError::BadUtf8, "\xE2\x82");         // truncated 3-byte
  expect_topic(TopicError::BadUtf8, "\xF0\x9F\x98");     // truncated 4-byte
  expect_topic(TopicError::BadUtf8, "\xE2\x82x");        // continuation byte missing
  expect_topic(TopicError::BadUtf8, "\x80");             // lone continuation byte
  expect_topic(TopicError::BadUtf8, "\xFF");
}

// Checks: the length is counted in bytes with the exact boundary.
void test_topic_length_in_bytes()
{
  expect_topic(TopicError::Ok, "abcd", 4);
  expect_topic(TopicError::TooLong, "abcde", 4);
  expect_topic(TopicError::Ok, "\xC5\xBC\xC5\xBC", 4);     // "żż": 2 characters, 4 bytes
  expect_topic(TopicError::TooLong, "\xC5\xBC\xC5\xBC" "a", 4); // 3 characters, 5 bytes
  // Length is checked before the characters.
  expect_topic(TopicError::TooLong, "+++++", 4);
}

// Checks: Polish texts of every reason.
void test_topic_error_texts()
{
  char buf[64];
  TEST_ASSERT_EQUAL_STRING("temat jest pusty", topic_error_text(TopicError::Empty, 96, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("temat za długi (max 96 znaków)",
                           topic_error_text(TopicError::TooLong, 96, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("temat nie może zawierać „+” ani „#”",
                           topic_error_text(TopicError::Wildcard, 96, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("temat zawiera znak sterujący", topic_error_text(TopicError::Control, 96, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("temat nie jest poprawnym UTF-8",
                           topic_error_text(TopicError::BadUtf8, 96, buf, sizeof buf));
}

// Checks: client id rules.
void test_client_id_rules()
{
  TEST_ASSERT_TRUE(client_id_valid("", 8));
  TEST_ASSERT_TRUE(client_id_valid("panel_1-a", 9));
  TEST_ASSERT_FALSE(client_id_valid("panel_1-ab", 9));
  TEST_ASSERT_FALSE(client_id_valid("panel 1", 9));
  TEST_ASSERT_FALSE(client_id_valid("a/b", 9));
}

// Checks: field path rules.
void test_field_path_rules()
{
  TEST_ASSERT_TRUE(field_path_valid("", 8));
  TEST_ASSERT_TRUE(field_path_valid("temp", 8));
  TEST_ASSERT_TRUE(field_path_valid("a.b_c-1", 8));
  TEST_ASSERT_FALSE(field_path_valid("a.b_c-12", 7));
  TEST_ASSERT_FALSE(field_path_valid(".a", 8));
  TEST_ASSERT_FALSE(field_path_valid("a.", 8));
  TEST_ASSERT_FALSE(field_path_valid("a..b", 8));
  TEST_ASSERT_FALSE(field_path_valid("a[0]", 8));
}

// Checks: default prefix and topics.
void test_default_prefix_and_topics()
{
  char prefix[32];
  TEST_ASSERT_TRUE(effective_prefix(prefix, sizeof prefix, "", "panel-salon"));
  TEST_ASSERT_EQUAL_STRING("/cluBridge/panel-salon", prefix);
  TEST_ASSERT_TRUE(effective_prefix(prefix, sizeof prefix, "home/p1", "panel-salon"));
  TEST_ASSERT_EQUAL_STRING("home/p1", prefix);
  char topic[64];
  TEST_ASSERT_TRUE(port_topic(topic, sizeof topic, "grenton/panel", 100000003, "dout0", true));
  TEST_ASSERT_EQUAL_STRING("grenton/panel/100000003/dout0/state", topic);
  TEST_ASSERT_TRUE(port_topic(topic, sizeof topic, "grenton/panel", 100000003, "din0", false));
  TEST_ASSERT_EQUAL_STRING("grenton/panel/100000003/din0/set", topic);
  TEST_ASSERT_TRUE(status_topic(topic, sizeof topic, "grenton/panel"));
  TEST_ASSERT_EQUAL_STRING("grenton/panel/status", topic);
}

// Checks: topic buffer limits.
void test_topic_buffer_limits()
{
  char out[21]; // "grenton/p/status" is 16 characters
  TEST_ASSERT_TRUE(status_topic(out, 17, "grenton/p"));
  TEST_ASSERT_FALSE(status_topic(out, 16, "grenton/p"));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_FALSE(effective_prefix(out, 10, "", "panel"));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_FALSE(effective_prefix(out, sizeof out, "bad/+", "panel"));
  // A leading '/' is taken (an empty first level); an empty level inside is not.
  TEST_ASSERT_TRUE(effective_prefix(out, sizeof out, "/home", "panel"));
  TEST_ASSERT_EQUAL_STRING("/home", out);
  TEST_ASSERT_FALSE(effective_prefix(out, sizeof out, "/home//x", "panel"));
  TEST_ASSERT_EQUAL_STRING("", out);
}

// Checks: ca pem check.
void test_ca_pem_check()
{
  const char good[] = "-----BEGIN CERTIFICATE-----\nMIIB\n-----END CERTIFICATE-----\n";
  TEST_ASSERT_TRUE(ca_pem_valid(good, sizeof good - 1));
  const char no_end[] = "-----BEGIN CERTIFICATE-----\nMIIB\n-----END CERT";
  TEST_ASSERT_FALSE(ca_pem_valid(no_end, sizeof no_end - 1));
  const char key[] = "-----BEGIN PRIVATE KEY-----\nMIIB\n-----END CERTIFICATE-----\n";
  TEST_ASSERT_FALSE(ca_pem_valid(key, sizeof key - 1));
  const char binary[] = "-----BEGIN CERTIFICATE-----\n\x01\n-----END CERTIFICATE-----\n";
  TEST_ASSERT_FALSE(ca_pem_valid(binary, sizeof binary - 1));
  TEST_ASSERT_FALSE(ca_pem_valid("", 0));
}

// --- Channel file ---

// Checks: config parses both directions.
void test_config_parses_both_directions()
{
  const ConfigResult r = parse(R"({"type":"mqtt","name":"MQTT dom","schema":1,"board":"test-board","channels":[
      {"id":"temp-salon","dir":"in","field":"sensor.temp"},
      {"id":"lampa","dir":"out","topic":"dom/lampa"}]})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::Ok), static_cast<uint8_t>(r.error));
  TEST_ASSERT_EQUAL_STRING("MQTT dom", g_cfg.name);
  TEST_ASSERT_EQUAL_UINT8(2, g_cfg.count);
  TEST_ASSERT_EQUAL_STRING("temp-salon", g_cfg.ch[0].id);
  TEST_ASSERT_TRUE(g_cfg.ch[0].dir == Dir::In);
  TEST_ASSERT_EQUAL_STRING("sensor.temp", g_cfg.ch[0].field);
  TEST_ASSERT_EQUAL_STRING("", g_cfg.ch[0].topic);
  TEST_ASSERT_TRUE(g_cfg.ch[1].dir == Dir::Out);
  TEST_ASSERT_EQUAL_STRING("dom/lampa", g_cfg.ch[1].topic);
}

// Checks: config channel limit.
void test_config_channel_limit()
{
  const char *four = R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"a","dir":"in"},{"id":"b","dir":"in"},{"id":"c","dir":"out"},{"id":"d","dir":"out"}]})";
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::Ok), static_cast<uint8_t>(parse(four).error));
  const char *five = R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"a","dir":"in"},{"id":"b","dir":"in"},{"id":"c","dir":"out"},{"id":"d","dir":"out"},
      {"id":"e","dir":"in"}]})";
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::TooMany), static_cast<uint8_t>(parse(five).error));
}

// Checks: config topic and field length limits.
void test_config_topic_and_field_length_limits()
{
  // kLimits.topic_max = 32, field_max = 16.
  ConfigResult r = parse(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"a","dir":"in","topic":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","field":"ffffffffffffffff"}]})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::Ok), static_cast<uint8_t>(r.error));
  r = parse(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"a","dir":"in","topic":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"}]})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::TopicInvalid), static_cast<uint8_t>(r.error));
  TEST_ASSERT_EQUAL_UINT8(0, r.channel);
  r = parse(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"a","dir":"in","field":"fffffffffffffffff"}]})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::FieldInvalid), static_cast<uint8_t>(r.error));
}

// Checks: a refused channel topic carries its reason and the API text names it; the leading '/' topic is
// accepted.
void test_config_topic_reason_and_text()
{
  ConfigResult r = parse(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"a","dir":"in","topic":"/kc868/temps/28b4c73bb222074a"}]})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::Ok), static_cast<uint8_t>(r.error));
  char buf[64];
  r = parse(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"a","dir":"in","topic":"a/#"}]})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(TopicError::Wildcard), static_cast<uint8_t>(r.topic));
  TEST_ASSERT_EQUAL_STRING("temat nie może zawierać „+” ani „#”", config_result_text(r, 32, buf, sizeof buf));
  // Longer than the channel buffer (kTopicCap): still the length reason.
  char json[512];
  char longest[kTopicCap + 2];
  std::memset(longest, 'a', sizeof longest - 1);
  longest[sizeof longest - 1] = '\0';
  std::snprintf(json, sizeof json,
                R"({"type":"mqtt","name":"M","schema":1,"board":"test-board",)"
                R"("channels":[{"id":"a","dir":"in","topic":"%s"}]})",
                longest);
  r = parse(json);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(TopicError::TooLong), static_cast<uint8_t>(r.topic));
  TEST_ASSERT_EQUAL_STRING("temat za długi (max 32 znaków)", config_result_text(r, 32, buf, sizeof buf));
  // U+0000 inside the JSON string is a control character, not a cut-off topic.
  r = parse(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"a","dir":"in","topic":"a\u0000b"}]})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::TopicInvalid), static_cast<uint8_t>(r.error));
  TEST_ASSERT_EQUAL_STRING("temat zawiera znak sterujący", config_result_text(r, 32, buf, sizeof buf));
  r = parse(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"a","dir":"in","topic":5}]})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(TopicError::Ok), static_cast<uint8_t>(r.topic));
  TEST_ASSERT_EQUAL_STRING("temat musi być tekstem", config_result_text(r, 32, buf, sizeof buf));
  r = parse(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[{"id":"a","dir":"x"}]})");
  TEST_ASSERT_EQUAL_STRING("kierunek kanału: wejście albo wyjście", config_result_text(r, 32, buf, sizeof buf));
}

// Checks: config rejects bad channels.
void test_config_rejects_bad_channels()
{
  struct Case
  {
    const char *channel;
    ConfigError error;
  };
  const Case cases[] = {
      {R"({"id":"","dir":"in"})", ConfigError::IdInvalid},
      {R"({"id":"Big","dir":"in"})", ConfigError::IdInvalid},
      {R"({"id":"a234567890123456x","dir":"in"})", ConfigError::IdInvalid},
      {R"({"id":"a","dir":"both"})", ConfigError::DirInvalid},
      {R"({"id":"a","dir":"in","topic":"a/+"})", ConfigError::TopicInvalid},
      {R"({"id":"a","dir":"in","field":"a..b"})", ConfigError::FieldInvalid},
      {R"(5)", ConfigError::ChannelNotObject},
  };
  for (const Case &c : cases)
  {
    char json[256];
    std::snprintf(json, sizeof json, R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[%s]})",
                  c.channel);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(static_cast<uint8_t>(c.error), static_cast<uint8_t>(parse(json).error),
                                    c.channel);
  }
}

// Checks: config duplicate id.
void test_config_timeout_limit_and_duplicate_id()
{
  const ConfigResult r = parse(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"a","dir":"in"},{"id":"a","dir":"out"}]})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::IdDuplicate), static_cast<uint8_t>(r.error));
  TEST_ASSERT_EQUAL_UINT8(1, r.channel);
}

// Checks: config file level errors.
void test_config_file_level_errors()
{
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::NotObject), static_cast<uint8_t>(parse("[1]").error));
  ConfigResult r = parse(R"({"type":"mqtt","name":"M","schema":1,"board":"other","channels":[]})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::File), static_cast<uint8_t>(r.error));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(plugins::InstanceFileError::WrongBoard),
                          static_cast<uint8_t>(r.file));
  r = parse(R"({"type":"mqtt","name":"M","schema":2,"board":"test-board","channels":[]})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(plugins::InstanceFileError::UnknownSchema),
                          static_cast<uint8_t>(r.file));
  r = parse(R"({"type":"esp32","name":"M","schema":1,"board":"test-board","channels":[]})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::WrongType), static_cast<uint8_t>(r.error));
  r = parse(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board"})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::ChannelsNotArray), static_cast<uint8_t>(r.error));
}

// Checks: config write and read back.
void test_config_write_and_read_back()
{
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::Ok),
                          static_cast<uint8_t>(parse(R"({"type":"mqtt","name":"MQTT","schema":1,"board":"test-board",
      "channels":[{"id":"t","dir":"in","field":"temp"},
                  {"id":"l","dir":"out","field":"x"}]})").error));
  static Config saved;
  saved = g_cfg;
  JsonDocument scratch;
  char text[512];
  const std::size_t n = write_config(saved, kBoard, scratch, text, sizeof text);
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_EQUAL_STRING(
      R"({"type":"mqtt","name":"MQTT","schema":1,"board":"test-board","channels":[)"
      R"({"id":"t","dir":"in","topic":"","field":"temp"},)"
      R"({"id":"l","dir":"out","topic":"","field":"x"}]})",
      text);
  // A fresh structure loaded from the text equals the saved one.
  config_defaults(g_cfg);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::Ok), static_cast<uint8_t>(parse(text).error));
  TEST_ASSERT_TRUE(config_equal(saved, g_cfg));
  g_cfg.ch[1].field[0] = '\0';
  TEST_ASSERT_FALSE(config_equal(saved, g_cfg));
  // Too small a buffer: nothing written.
  TEST_ASSERT_EQUAL_UINT32(0, write_config(saved, kBoard, scratch, text, 40));
}

// Checks: qos, timeout_s and retain of an older file are ignored whatever their value (D-41): values the
// parser refused before 0.1.262 (QoS 2, a negative or too long timeout, retain not a bool) still load.
void test_config_old_channel_options_ignored()
{
  const ConfigResult r = parse(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"a","dir":"in","qos":2,"timeout_s":-1},{"id":"b","dir":"in","timeout_s":4294967296},
      {"id":"c","dir":"out","retain":1,"qos":"x"},{"id":"d","dir":"out","retain":true,"timeout_s":5}]})");
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::Ok), static_cast<uint8_t>(r.error));
  TEST_ASSERT_EQUAL_UINT8(4, g_cfg.count);
}

// Checks: the one QoS of every channel is 0, the default of a channel before 0.1.262 (D-41).
void test_fixed_qos_is_zero()
{
  TEST_ASSERT_EQUAL_INT(0, kQos);
}

// Checks: config defaults and names.
void test_config_defaults_and_names()
{
  config_defaults(g_cfg);
  TEST_ASSERT_EQUAL_STRING("MQTT", g_cfg.name);
  TEST_ASSERT_EQUAL_UINT8(0, g_cfg.count);
  TEST_ASSERT_EQUAL_STRING("in", dir_name(Dir::In));
  TEST_ASSERT_EQUAL_STRING("out", dir_name(Dir::Out));
  TEST_ASSERT_EQUAL_STRING("typ kanału nie pasuje do kierunku", config_error_text(ConfigError::TypeInvalid));
}

// --- Payload ---

// Checks: binary literals bare.
void test_binary_literals_bare()
{
  bool ok = false;
  TEST_ASSERT_FALSE(bin("0", ok));
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_TRUE(bin("1", ok));
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_FALSE(bin("false", ok));
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_TRUE(bin("true", ok));
  TEST_ASSERT_TRUE(ok);
  // "1 " is taken since 0.3.31: trailing white space of a bare payload is ignored (test_mqtt_inspect).
  const char *bad[] = {"2", "ON", "on", "TRUE", " 1", "01", "1.0", "yes", "{\"v\":1}"};
  for (const char *b : bad)
  {
    bin(b, ok);
    TEST_ASSERT_FALSE_MESSAGE(ok, b);
  }
}

// Checks: binary literals json field.
void test_binary_literals_json_field()
{
  struct Case
  {
    const char *json;
    bool value;
  };
  const Case good[] = {
      {R"({"v":true})", true},   {R"({"v":false})", false}, {R"({"v":1})", true},     {R"({"v":0})", false},
      {R"({"v":1.0})", true},    {R"({"v":0.0})", false},   {R"({"v":"1"})", true},   {R"({"v":"0"})", false},
      {R"({"v":"true"})", true}, {R"({"v":"false"})", false},
  };
  for (const Case &c : good)
  {
    Decoded d;
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(static_cast<uint8_t>(DecodeError::Ok),
                                    static_cast<uint8_t>(dec(c.json, "v", Target::Binary, {}, d)), c.json);
    TEST_ASSERT_EQUAL_MESSAGE(c.value, d.binary, c.json);
  }
  const char *bad[] = {R"({"v":2})", R"({"v":0.5})", R"({"v":"on"})", R"({"v":[1]})", R"({"v":{}})"};
  for (const char *b : bad)
  {
    Decoded d;
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(static_cast<uint8_t>(DecodeError::NotBinary),
                                    static_cast<uint8_t>(dec(b, "v", Target::Binary, {}, d)), b);
  }
}

// Checks: number bare and json.
void test_number_bare_and_json()
{
  Decoded d;
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::Ok),
                          static_cast<uint8_t>(dec("23.5", "", Target::Number, kOneWire, d)));
  TEST_ASSERT_EQUAL_FLOAT(23.5, d.number);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::Ok),
                          static_cast<uint8_t>(dec("-4", "", Target::Number, kOneWire, d)));
  TEST_ASSERT_EQUAL_FLOAT(-4.0, d.number);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::Ok),
                          static_cast<uint8_t>(dec("1e1", "", Target::Number, kOneWire, d)));
  TEST_ASSERT_EQUAL_FLOAT(10.0, d.number);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::Ok),
                          static_cast<uint8_t>(dec(R"({"t":21.25})", "t", Target::Number, kOneWire, d)));
  TEST_ASSERT_EQUAL_FLOAT(21.25, d.number);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::Ok),
                          static_cast<uint8_t>(dec(R"({"t":"7.5"})", "t", Target::Number, kOneWire, d)));
  TEST_ASSERT_EQUAL_FLOAT(7.5, d.number);
}

// Checks: number rejects non numbers.
void test_number_rejects_non_numbers()
{
  // "1 " is taken since 0.3.31: trailing white space of a bare payload is ignored (test_mqtt_inspect).
  const char *bare[] = {"abc", "1abc", " 1", "nan", "inf", "true"};
  for (const char *b : bare)
  {
    Decoded d;
    d.number = 99;
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(static_cast<uint8_t>(DecodeError::NotNumber),
                                    static_cast<uint8_t>(dec(b, "", Target::Number, kOneWire, d)), b);
    TEST_ASSERT_EQUAL_FLOAT(99.0, d.number); // unchanged
  }
  Decoded d;
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::NotNumber),
                          static_cast<uint8_t>(dec(R"({"t":true})", "t", Target::Number, kOneWire, d)));
  // A JSON null is no value at all.
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::FieldMissing),
                          static_cast<uint8_t>(dec(R"({"t":null})", "t", Target::Number, kOneWire, d)));
}

// Checks: number ranges per kind.
void test_number_ranges_per_kind()
{
  struct Case
  {
    Range range;
    const char *low_ok;
    const char *high_ok;
    const char *below;
    const char *above;
  };
  const Case cases[] = {
      {kOneWire, "-55", "125", "-55.01", "125.01"},
      {kPanelTemp, "0", "45", "-0.1", "45.1"},
      {kPanelLight, "0", "100", "-1", "100.5"},
      {kAnalogIn, "0", "10", "-0.01", "10.01"},
  };
  for (const Case &c : cases)
  {
    Decoded d;
    TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(dec(c.low_ok, "", Target::Number, c.range, d)));
    TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(dec(c.high_ok, "", Target::Number, c.range, d)));
    d.number = 5;
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::OutOfRange),
                            static_cast<uint8_t>(dec(c.below, "", Target::Number, c.range, d)));
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::OutOfRange),
                            static_cast<uint8_t>(dec(c.above, "", Target::Number, c.range, d)));
    TEST_ASSERT_EQUAL_FLOAT(5.0, d.number);
  }
}

// Checks: field path walk.
void test_field_path_walk()
{
  Decoded d;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(dec(R"({"a":{"b":{"c":3}}})", "a.b.c", Target::Number,
                                                     kOneWire, d)));
  TEST_ASSERT_EQUAL_FLOAT(3.0, d.number);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::FieldMissing),
                          static_cast<uint8_t>(dec(R"({"a":{"b":1}})", "a.c", Target::Number, kOneWire, d)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::FieldMissing),
                          static_cast<uint8_t>(dec(R"({"a":5})", "a.b", Target::Number, kOneWire, d)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::FieldMissing),
                          static_cast<uint8_t>(dec(R"({"ab":5})", "a", Target::Number, kOneWire, d)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::NotJson),
                          static_cast<uint8_t>(dec("23.5", "t", Target::Number, kOneWire, d)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::NotJson),
                          static_cast<uint8_t>(dec(R"({"t":1)", "t", Target::Number, kOneWire, d)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::NotJson),
                          static_cast<uint8_t>(dec("[1]", "t", Target::Number, kOneWire, d)));
}

// Checks: payload length limits.
void test_payload_length_limits()
{
  Decoded d;
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::Empty),
                          static_cast<uint8_t>(decode_payload("", 0, "", Target::Binary, {}, 4, nullptr, d)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::Ok),
                          static_cast<uint8_t>(decode_payload("true", 4, "", Target::Binary, {}, 4, nullptr, d)));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(DecodeError::TooLong),
                          static_cast<uint8_t>(decode_payload("false", 5, "", Target::Binary, {}, 4, nullptr, d)));
  TEST_ASSERT_EQUAL_STRING("too_long", decode_error_name(DecodeError::TooLong));
  TEST_ASSERT_EQUAL_STRING("out_of_range", decode_error_name(DecodeError::OutOfRange));
}

// Checks: payload not terminated.
void test_payload_not_terminated()
{
  // Only `len` bytes count: "10" with len 1 is "1".
  Decoded d;
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode_payload("10", 1, "", Target::Binary, {}, 8, nullptr, d)));
  TEST_ASSERT_TRUE(d.binary);
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(decode_payload("7.5x", 3, "", Target::Number, kOneWire, 8,
                                                                 nullptr, d)));
  TEST_ASSERT_EQUAL_FLOAT(7.5, d.number);
}

// --- Rate, timeout, outputs ---

// Checks: rate meter windows.
void test_rate_meter_windows()
{
  RateMeter m;
  TEST_ASSERT_EQUAL_UINT32(0, rate_value(m, 1000));
  rate_add(m, 1100, 3);
  rate_add(m, 1999, 2);
  TEST_ASSERT_EQUAL_UINT32(0, rate_value(m, 1999)); // window not finished
  TEST_ASSERT_EQUAL_UINT32(5, rate_value(m, 2000));
  rate_add(m, 2500, 1);
  TEST_ASSERT_EQUAL_UINT32(1, rate_value(m, 3000));
  TEST_ASSERT_EQUAL_UINT32(0, rate_value(m, 5100)); // a whole window without messages
}

// Checks: input timeout boundary.
void test_input_timeout_boundary()
{
  InputState s;
  TEST_ASSERT_TRUE(input_tick(s, 100000, 10) == InputEvent::None); // no value yet: nothing to time out
  input_received(s, 1000);
  TEST_ASSERT_TRUE(input_tick(s, 11000, 10) == InputEvent::None); // exactly 10 s
  TEST_ASSERT_TRUE(input_tick(s, 11001, 10) == InputEvent::NoData);
  TEST_ASSERT_FALSE(s.has_value);
  TEST_ASSERT_TRUE(input_tick(s, 20000, 10) == InputEvent::None); // once
  input_received(s, 20000);
  TEST_ASSERT_TRUE(s.has_value);
  TEST_ASSERT_TRUE(input_tick(s, 900000, 0) == InputEvent::None); // timeout 0 = never
}

// Checks: output payload text.
void test_output_payload_text()
{
  char t[kOutTextMax + 1];
  format_binary(true, t, sizeof t);
  TEST_ASSERT_EQUAL_STRING("1", t);
  format_binary(false, t, sizeof t);
  TEST_ASSERT_EQUAL_STRING("0", t);
  const struct
  {
    double v;
    const char *text;
  } cases[] = {{5.0, "5"}, {2.5, "2.5"}, {3.333, "3.33"}, {-0.5, "-0.5"}, {-0.001, "0"}, {10.0, "10"},
               {0.104, "0.1"}, {7.996, "8"}};
  for (const auto &c : cases)
  {
    format_number(c.v, t, sizeof t);
    TEST_ASSERT_EQUAL_STRING(c.text, t);
  }
}

// Checks: output publish on change only.
void test_output_publish_on_change_only()
{
  OutputState s;
  TEST_ASSERT_TRUE(output_due(s, "0", false)); // never sent
  output_sent(s, "0");
  TEST_ASSERT_FALSE(output_due(s, "0", false)); // unchanged
  TEST_ASSERT_TRUE(output_due(s, "1", false));
  TEST_ASSERT_TRUE(output_due(s, "0", true)); // after a reconnect
  output_sent(s, "1");
  TEST_ASSERT_EQUAL_STRING("1", s.last);
}

// Checks: delivery binary on change only.
void test_delivery_binary_on_change_only()
{
  Delivery d;
  TEST_ASSERT_FALSE(delivery_due(d, true)); // nothing offered
  delivery_offer(d, 1);
  TEST_ASSERT_TRUE(delivery_due(d, true));
  delivery_done(d);
  delivery_offer(d, 1);
  TEST_ASSERT_FALSE(delivery_due(d, true)); // repeated "1": no new edge
  delivery_skip(d);
  TEST_ASSERT_FALSE(d.pending);
  delivery_offer(d, 0);
  TEST_ASSERT_TRUE(delivery_due(d, true));
}

// Checks: delivery value every message and retry.
void test_delivery_value_every_message_and_retry()
{
  Delivery d;
  delivery_offer(d, 21.5);
  delivery_done(d);
  delivery_offer(d, 21.5);
  TEST_ASSERT_TRUE(delivery_due(d, false)); // a value port takes every report
  // Queue full: the value stays; a newer one replaces it.
  delivery_offer(d, 22.0);
  TEST_ASSERT_TRUE(d.pending);
  TEST_ASSERT_EQUAL_FLOAT(22.0f, static_cast<float>(d.value));
}

// Checks: delivery replay after lua load.
void test_delivery_replay_after_lua_load()
{
  Delivery d;
  delivery_replay(d);
  TEST_ASSERT_FALSE(d.pending); // nothing posted yet: nothing to replay
  delivery_offer(d, 1);
  delivery_done(d);
  delivery_replay(d);
  TEST_ASSERT_TRUE(delivery_due(d, true)); // same value, still due once
  delivery_done(d);
  delivery_offer(d, 1);
  TEST_ASSERT_FALSE(delivery_due(d, true));
}

// --- Client, errors ---

// Checks: client action table.
void test_client_action_table()
{
  ClientInputs in;
  TEST_ASSERT_TRUE(client_action(in) == ClientAction::None); // off, not running
  in.enabled = true;
  in.settings_valid = true;
  TEST_ASSERT_TRUE(client_action(in) == ClientAction::None); // no network yet
  in.network_up = true;
  TEST_ASSERT_TRUE(client_action(in) == ClientAction::Start);
  in.running = true;
  TEST_ASSERT_TRUE(client_action(in) == ClientAction::None);
  in.network_up = false;
  TEST_ASSERT_TRUE(client_action(in) == ClientAction::None); // the client reconnects itself
  in.restart = true;
  TEST_ASSERT_TRUE(client_action(in) == ClientAction::Stop);
  in.restart = false;
  in.settings_valid = false;
  TEST_ASSERT_TRUE(client_action(in) == ClientAction::Stop);
  in.settings_valid = true;
  in.enabled = false;
  TEST_ASSERT_TRUE(client_action(in) == ClientAction::Stop);
  in.running = false;
  in.network_up = true;
  TEST_ASSERT_TRUE(client_action(in) == ClientAction::None); // disabled: no start
}

// Checks: error classification.
void test_error_classification()
{
  TEST_ASSERT_TRUE(classify_error(1, 0, false) == LastError::Transport);
  TEST_ASSERT_TRUE(classify_error(1, 0, true) == LastError::Tls);
  TEST_ASSERT_TRUE(classify_error(2, 4, false) == LastError::Auth);
  TEST_ASSERT_TRUE(classify_error(2, 5, false) == LastError::Auth);
  TEST_ASSERT_TRUE(classify_error(2, 3, false) == LastError::Refused);
  TEST_ASSERT_TRUE(classify_error(3, 0, false) == LastError::Subscribe);
  TEST_ASSERT_TRUE(classify_error(0, 0, false) == LastError::None);
  TEST_ASSERT_EQUAL_STRING("auth", last_error_name(LastError::Auth));
  TEST_ASSERT_EQUAL_STRING("ca_missing", last_error_name(LastError::CaMissing));
  TEST_ASSERT_EQUAL_STRING("tls_unsupported", last_error_name(LastError::TlsUnsupported));
  TEST_ASSERT_EQUAL_STRING("low_memory", last_error_name(LastError::LowMemory));
}

// Remaining-length field of MQTT 3.1.1: 1 byte up to 127, 2 up to 16 383, 3 up to 2 097 151, 4 above (each limit
// and one above).
void test_remaining_length_bytes()
{
  TEST_ASSERT_EQUAL_size_t(1u, remaining_length_bytes(0));
  TEST_ASSERT_EQUAL_size_t(1u, remaining_length_bytes(127));
  TEST_ASSERT_EQUAL_size_t(2u, remaining_length_bytes(128));
  TEST_ASSERT_EQUAL_size_t(2u, remaining_length_bytes(16383));
  TEST_ASSERT_EQUAL_size_t(3u, remaining_length_bytes(16384));
  TEST_ASSERT_EQUAL_size_t(3u, remaining_length_bytes(2097151));
  TEST_ASSERT_EQUAL_size_t(4u, remaining_length_bytes(2097152));
}

// Longest frames (Z-742): a PUBLISH of the plugin's 96 B topic and 256 B payload (cfg::kMqttTopicMax,
// cfg::kMqttPayloadMax) is 359 B, a 1 B topic and payload 8 B; CONNECT with client id 32, will topic 96, "offline",
// user 48 and password 64 (settings maxima) is 270 B, with empty strings 22 B; every board's esp-mqtt buffers hold
// both, the S3 boards keep 1024 B, the KC868-A8 512 B.
void test_frame_max_and_board_buffers()
{
  TEST_ASSERT_EQUAL_size_t(359u, publish_frame_max(96, 256));
  TEST_ASSERT_EQUAL_size_t(8u, publish_frame_max(1, 1));
  TEST_ASSERT_EQUAL_size_t(270u, connect_frame_max(32, 96, sizeof(kOffline) - 1, 48, 64));
  TEST_ASSERT_EQUAL_size_t(22u, connect_frame_max(0, 0, 0, 0, 0));
  for (const board_model::BufferLimits &b : { board_spec::esp32s3_devkit::kSpec.limits.buffers,
                                              board_spec::waveshare_s3_lcd43::kSpec.limits.buffers })
  {
    TEST_ASSERT_EQUAL_UINT16(1024, b.mqtt_in_buffer_bytes);
    TEST_ASSERT_EQUAL_UINT16(1024, b.mqtt_out_buffer_bytes);
  }
  const board_model::BufferLimits &kc = board_spec::kc868_a8::kSpec.limits.buffers;
  TEST_ASSERT_EQUAL_UINT16(512, kc.mqtt_in_buffer_bytes);
  TEST_ASSERT_EQUAL_UINT16(512, kc.mqtt_out_buffer_bytes);
  TEST_ASSERT_TRUE(publish_frame_max(96, 256) <= kc.mqtt_in_buffer_bytes);
  TEST_ASSERT_TRUE(connect_frame_max(32, 96, sizeof(kOffline) - 1, 48, 64) <= kc.mqtt_out_buffer_bytes);
}

// Session memory check: free equal to the threshold passes, one byte below is NoFree (also when the block is short:
// free comes first); the largest block equal to the session block passes, one byte below is NoBlock.
void test_session_memory()
{
  TEST_ASSERT_TRUE(session_memory(73728, 8576, 73728, 8576) == SessionMemory::Fits);
  TEST_ASSERT_TRUE(session_memory(73727, 8576, 73728, 8576) == SessionMemory::NoFree);
  TEST_ASSERT_TRUE(session_memory(73727, 100, 73728, 8576) == SessionMemory::NoFree);
  TEST_ASSERT_TRUE(session_memory(90000, 8575, 73728, 8576) == SessionMemory::NoBlock);
  TEST_ASSERT_TRUE(session_memory(0, 0, 0, 0) == SessionMemory::Fits);
}

// Session gate: due at once after the start and after a reset; a stored Fits is never due again; a refusal is due
// again exactly `period_ms` later (one ms earlier not), also across the wrap of the clock; the first refusal after
// nothing or after Fits starts an episode (logged once), a repeated one (either kind) does not; a reset keeps the
// period.
void test_session_gate()
{
  SessionGate g;
  g.period_ms = 5000;
  TEST_ASSERT_TRUE(session_check_due(g, 0));
  TEST_ASSERT_TRUE(session_record(g, 100, SessionMemory::NoFree));
  TEST_ASSERT_FALSE(session_check_due(g, 5099));
  TEST_ASSERT_TRUE(session_check_due(g, 5100));
  TEST_ASSERT_FALSE(session_record(g, 5100, SessionMemory::NoBlock));
  TEST_ASSERT_FALSE(session_record(g, 10100, SessionMemory::NoFree));
  TEST_ASSERT_FALSE(session_record(g, 15100, SessionMemory::Fits));
  TEST_ASSERT_FALSE(session_check_due(g, 99999));
  TEST_ASSERT_TRUE(session_record(g, 20000, SessionMemory::NoBlock));
  session_reset(g);
  TEST_ASSERT_EQUAL_UINT32(5000u, g.period_ms);
  TEST_ASSERT_FALSE(g.checked);
  TEST_ASSERT_TRUE(session_check_due(g, 1));
  TEST_ASSERT_FALSE(session_record(g, 1, SessionMemory::Fits));
  // Wrap: refused at 0xFFFFF000, due again 5000 ms later at 0x00000388.
  session_reset(g);
  TEST_ASSERT_TRUE(session_record(g, 0xFFFFF000u, SessionMemory::NoFree));
  TEST_ASSERT_FALSE(session_check_due(g, 0x00000387u));
  TEST_ASSERT_TRUE(session_check_due(g, 0x00000388u));
}

// Gate step (Z-742): a due check waits while a web request runs (nothing stored, still due afterwards) and checks
// when none runs; a check that is not due uses the stored result, busy or not (a stored Fits, and a refusal within its
// period).
void test_session_gate_step()
{
  SessionGate g;
  g.period_ms = 5000;
  TEST_ASSERT_TRUE(session_gate_step(g, 0, true) == GateStep::Wait);
  TEST_ASSERT_FALSE(g.checked);
  TEST_ASSERT_TRUE(session_gate_step(g, 10, false) == GateStep::Check);
  session_record(g, 10, SessionMemory::NoFree);
  TEST_ASSERT_TRUE(session_gate_step(g, 5009, false) == GateStep::UseLast);
  TEST_ASSERT_TRUE(session_gate_step(g, 5009, true) == GateStep::UseLast);
  TEST_ASSERT_TRUE(session_gate_step(g, 5010, true) == GateStep::Wait);
  TEST_ASSERT_TRUE(session_gate_step(g, 5010, false) == GateStep::Check);
  session_record(g, 5010, SessionMemory::Fits);
  TEST_ASSERT_TRUE(session_gate_step(g, 99999, true) == GateStep::UseLast);
  TEST_ASSERT_TRUE(session_gate_step(g, 99999, false) == GateStep::UseLast);
}

// Settings error: off gives none; mqtts:// on a board without TLS wins over a missing CA; CA missing alone.
void test_settings_error()
{
  TEST_ASSERT_TRUE(settings_error(false, true, false, true) == LastError::None);
  TEST_ASSERT_TRUE(settings_error(true, true, false, true) == LastError::TlsUnsupported);
  TEST_ASSERT_TRUE(settings_error(true, true, false, false) == LastError::TlsUnsupported);
  TEST_ASSERT_TRUE(settings_error(true, true, true, true) == LastError::CaMissing);
  TEST_ASSERT_TRUE(settings_error(true, false, false, false) == LastError::None);
  TEST_ASSERT_TRUE(settings_error(true, true, true, false) == LastError::None);
}

// --- Bindings ---

// Checks: port roles.
void test_port_roles()
{
  using grenton::devices::PortKind;
  using grenton::devices::ValueKind;
  TEST_ASSERT_TRUE(port_role(PortKind::In, ValueKind::None) == PortRole::BinaryIn);
  TEST_ASSERT_TRUE(port_role(PortKind::Out, ValueKind::None) == PortRole::BinaryOut);
  TEST_ASSERT_TRUE(port_role(PortKind::Value, ValueKind::Temperature) == PortRole::NumberIn);
  TEST_ASSERT_TRUE(port_role(PortKind::Value, ValueKind::Light) == PortRole::NumberIn);
  TEST_ASSERT_TRUE(port_role(PortKind::Value, ValueKind::AnalogIn) == PortRole::NumberIn);
  TEST_ASSERT_TRUE(port_role(PortKind::Value, ValueKind::Voltage) == PortRole::None);
  TEST_ASSERT_TRUE(port_role(PortKind::ValueOut, ValueKind::AnalogOut) == PortRole::NumberOut);
  TEST_ASSERT_TRUE(role_fits(Dir::In, PortRole::BinaryIn));
  TEST_ASSERT_TRUE(role_fits(Dir::In, PortRole::NumberIn));
  TEST_ASSERT_FALSE(role_fits(Dir::In, PortRole::BinaryOut));
  TEST_ASSERT_TRUE(role_fits(Dir::Out, PortRole::NumberOut));
  TEST_ASSERT_FALSE(role_fits(Dir::Out, PortRole::None));
}

// Checks: binding issues.
void test_binding_issues()
{
  parse(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"t","dir":"in"},{"id":"l","dir":"out"}]})");
  using plugins::BindingIssue;
  TEST_ASSERT_TRUE(binding_issue("esp32/gpio6", PortRole::BinaryIn, g_cfg, true) == BindingIssue::None);
  TEST_ASSERT_TRUE(binding_issue("button3", PortRole::BinaryIn, g_cfg, true) == BindingIssue::None);
  TEST_ASSERT_TRUE(binding_issue("", PortRole::BinaryIn, g_cfg, true) == BindingIssue::None);
  TEST_ASSERT_TRUE(binding_issue("mqtt/t", PortRole::NumberIn, g_cfg, true) == BindingIssue::None);
  TEST_ASSERT_TRUE(binding_issue("mqtt/l", PortRole::BinaryOut, g_cfg, true) == BindingIssue::None);
  TEST_ASSERT_TRUE(binding_issue("mqtt/t", PortRole::BinaryOut, g_cfg, true) == BindingIssue::KindMismatch);
  TEST_ASSERT_TRUE(binding_issue("mqtt/x", PortRole::BinaryIn, g_cfg, true) == BindingIssue::UnknownChannel);
  TEST_ASSERT_TRUE(binding_issue("mqtt/t", PortRole::BinaryIn, g_cfg, false) == BindingIssue::ChannelDisabled);
  TEST_ASSERT_TRUE(binding_issue("mqtt/T", PortRole::BinaryIn, g_cfg, true) == BindingIssue::BadTarget);
  TEST_ASSERT_TRUE(plugins::target_in_plugin("mqtt/t", "mqtt"));
  TEST_ASSERT_FALSE(plugins::target_in_plugin("mqttx/t", "mqtt"));
  TEST_ASSERT_FALSE(plugins::target_in_plugin("mqtt", "mqtt"));
}

// --- 0.1.255: channel name, type, pause, output JSON, size, diff, reverse lookup ---

namespace
{

// Limits of the board (cfg::kMqtt* in app_config.h) for the tests of the new fields; the firmware
// asserts its own values against config_text_max() at compile time.
constexpr Limits kNamed{16, 96, 32, 32};

// Parses `json` into g_cfg with kNamed.
ConfigResult parse_named(const char *json)
{
  JsonDocument doc;
  deserializeJson(doc, json);
  return parse_config(doc.as<JsonVariantConst>(), kBoard, kNamed, g_cfg);
}

// Error of a file with the one channel `channel` under kNamed.
ConfigError channel_error(const char *channel)
{
  char json[512];
  std::snprintf(json, sizeof json, R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[%s]})",
                channel);
  return parse_named(json).error;
}

// Second configuration for the diff tests (static: about 9 KB).
Config g_next;

} // namespace

// Checks: a file written before 0.1.255 loads with type auto, no name, not paused, and is written back
// without its qos, timeout_s and retain (D-41) and without any new field.
void test_config_legacy_file_loads_as_auto()
{
  const char *legacy = R"({"type":"mqtt","name":"MQTT","schema":1,"board":"test-board","channels":[)"
                       R"({"id":"t","dir":"in","topic":"","qos":1,"field":"temp","timeout_s":60},)"
                       R"({"id":"l","dir":"out","topic":"dom/l","qos":0,"retain":true}]})";
  const char *saved = R"({"type":"mqtt","name":"MQTT","schema":1,"board":"test-board","channels":[)"
                      R"({"id":"t","dir":"in","topic":"","field":"temp"},)"
                      R"({"id":"l","dir":"out","topic":"dom/l"}]})";
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::Ok), static_cast<uint8_t>(parse_named(legacy).error));
  TEST_ASSERT_TRUE(g_cfg.ch[0].type == ChanType::Auto);
  TEST_ASSERT_TRUE(g_cfg.ch[1].type == ChanType::Auto);
  TEST_ASSERT_EQUAL_STRING("", g_cfg.ch[0].name);
  TEST_ASSERT_FALSE(g_cfg.ch[0].paused);
  TEST_ASSERT_FALSE(g_cfg.ch[1].paused);
  TEST_ASSERT_EQUAL_STRING("", g_cfg.ch[1].field);
  JsonDocument scratch;
  char text[512];
  TEST_ASSERT_TRUE(write_config(g_cfg, kBoard, scratch, text, sizeof text) > 0);
  TEST_ASSERT_EQUAL_STRING(saved, text);
}

// Checks: name, type, pause and the output field path are written and read back; the defaults are left
// out of the text.
void test_config_new_fields_round_trip()
{
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::Ok), static_cast<uint8_t>(parse_named(
      R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"t","name":"Temperatura salon","dir":"in","type":"temperature","paused":true},
      {"id":"r","name":"Przekaźnik #1","dir":"out","type":"binary","field":"relay.state"},
      {"id":"a","dir":"out","type":"auto","paused":false}]})").error));
  static Config saved;
  saved = g_cfg;
  TEST_ASSERT_EQUAL_STRING("Temperatura salon", saved.ch[0].name);
  TEST_ASSERT_TRUE(saved.ch[0].type == ChanType::Temperature);
  TEST_ASSERT_TRUE(saved.ch[0].paused);
  TEST_ASSERT_EQUAL_STRING("relay.state", saved.ch[1].field);
  JsonDocument scratch;
  char text[1024];
  TEST_ASSERT_TRUE(write_config(saved, kBoard, scratch, text, sizeof text) > 0);
  TEST_ASSERT_EQUAL_STRING(
      R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[)"
      R"({"id":"t","name":"Temperatura salon","dir":"in","type":"temperature","topic":"","field":"",)"
      R"("paused":true},)"
      R"({"id":"r","name":"Przekaźnik #1","dir":"out","type":"binary","topic":"",)"
      R"("field":"relay.state"},)"
      R"({"id":"a","dir":"out","topic":""}]})",
      text);
  config_defaults(g_cfg);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::Ok), static_cast<uint8_t>(parse_named(text).error));
  TEST_ASSERT_TRUE(config_equal(saved, g_cfg));
  g_cfg.ch[0].paused = false;
  TEST_ASSERT_FALSE(config_equal(saved, g_cfg));
  g_cfg = saved;
  std::snprintf(g_cfg.ch[0].name, sizeof g_cfg.ch[0].name, "%s", "inna");
  TEST_ASSERT_FALSE(config_equal(saved, g_cfg));
}

// Checks: the display name - optional, any text up to the byte limit, no control characters.
void test_config_name_rules()
{
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"in","name":"Lampa + # \"x\" ąę"})") == ConfigError::Ok);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"in","name":""})") == ConfigError::Ok);
  // 32 bytes accepted, 33 refused; "ą" counts 2 bytes.
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"in","name":"12345678901234567890123456789012"})") ==
                   ConfigError::Ok);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"in","name":"123456789012345678901234567890123"})") ==
                   ConfigError::NameInvalid);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"in","name":"1234567890123456789012345678901ą"})") ==
                   ConfigError::NameInvalid);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"in","name":"a\tb"})") == ConfigError::NameInvalid);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"in","name":"a\u0000b"})") == ConfigError::NameInvalid);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"in","name":5})") == ConfigError::NameInvalid);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"in","paused":1})") == ConfigError::PausedInvalid);
  TEST_ASSERT_TRUE(display_name_valid("", 32));
  TEST_ASSERT_FALSE(display_name_valid("\x7f", 32));
  TEST_ASSERT_FALSE(display_name_valid("\xc2\x85", 32)); // C1 control
  TEST_ASSERT_FALSE(display_name_valid("\xc3", 32));     // truncated UTF-8
}

// Checks: the type of each direction; an unknown type or one of the other direction is refused.
void test_config_type_per_direction()
{
  const char *in_ok[] = {"auto", "binary", "temperature", "light", "analog"};
  const char *out_ok[] = {"auto", "binary", "number"};
  char ch[128];
  for (const char *t : in_ok)
  {
    std::snprintf(ch, sizeof ch, R"({"id":"a","dir":"in","type":"%s"})", t);
    TEST_ASSERT_TRUE(channel_error(ch) == ConfigError::Ok);
    TEST_ASSERT_EQUAL_STRING(t, type_name(g_cfg.ch[0].type));
  }
  for (const char *t : out_ok)
  {
    std::snprintf(ch, sizeof ch, R"({"id":"a","dir":"out","type":"%s"})", t);
    TEST_ASSERT_TRUE(channel_error(ch) == ConfigError::Ok);
    TEST_ASSERT_EQUAL_STRING(t, type_name(g_cfg.ch[0].type));
  }
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"in","type":"number"})") == ConfigError::TypeInvalid);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"out","type":"temperature"})") == ConfigError::TypeInvalid);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"out","type":"light"})") == ConfigError::TypeInvalid);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"out","type":"analog"})") == ConfigError::TypeInvalid);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"in","type":"Binary"})") == ConfigError::TypeInvalid);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"in","type":1})") == ConfigError::TypeInvalid);
  // The output field path follows the input rules.
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"out","field":"relay.state"})") == ConfigError::Ok);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"out","field":"relay..state"})") == ConfigError::FieldInvalid);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"a","dir":"out","field":"123456789012345678901234567890123"})") ==
                   ConfigError::FieldInvalid);
}

// Checks: the id made from a name - lower case, Polish letters as base letters, other characters as one
// '-', trimmed, at most 16 characters, "kanal" for nothing left.
void test_channel_id_slug()
{
  config_defaults(g_cfg);
  char id[kIdMax + 1];
  make_channel_id("Temperatura Salon", g_cfg, id);
  TEST_ASSERT_EQUAL_STRING("temperatura-salo", id); // cut at 16
  make_channel_id("Łazienka – góra!", g_cfg, id);
  TEST_ASSERT_EQUAL_STRING("lazienka-gora", id);
  make_channel_id("ŻÓŁĆ źdźbło ĄĘŚŃ", g_cfg, id);
  TEST_ASSERT_EQUAL_STRING("zolc-zdzblo-aesn", id);
  make_channel_id("  --Lampa  1-- ", g_cfg, id);
  TEST_ASSERT_EQUAL_STRING("lampa-1", id);
  make_channel_id("", g_cfg, id);
  TEST_ASSERT_EQUAL_STRING("kanal", id);
  make_channel_id("€€€", g_cfg, id);
  TEST_ASSERT_EQUAL_STRING("kanal", id);
  make_channel_id(nullptr, g_cfg, id);
  TEST_ASSERT_EQUAL_STRING("kanal", id);
  make_channel_id("Salon-", g_cfg, id);
  TEST_ASSERT_EQUAL_STRING("salon", id);
}

// Checks: a taken id gets the first free suffix, the base shortened so the id stays within 16.
void test_channel_id_unique()
{
  TEST_ASSERT_TRUE(parse_named(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"lampa","dir":"out"},{"id":"lampa-2","dir":"out"},{"id":"kanal","dir":"in"},
      {"id":"temperatura-salo","dir":"in"}]})").error == ConfigError::Ok);
  char id[kIdMax + 1];
  make_channel_id("Lampa", g_cfg, id);
  TEST_ASSERT_EQUAL_STRING("lampa-3", id);
  make_channel_id("", g_cfg, id);
  TEST_ASSERT_EQUAL_STRING("kanal-2", id);
  make_channel_id("Temperatura salon", g_cfg, id);
  TEST_ASSERT_EQUAL_STRING("temperatura-sa-2", id);
  make_channel_id("Nowy", g_cfg, id);
  TEST_ASSERT_EQUAL_STRING("nowy", id);
}

// Checks: channels saved without an id get one from the name, unique also against ids written later in
// the list; an id present but empty is still an error.
void test_config_generates_missing_ids()
{
  TEST_ASSERT_TRUE(parse_named(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"name":"Lampa","dir":"out"},{"name":"Lampa","dir":"out"},{"id":"lampa-2","dir":"in"},
      {"dir":"in"}]})").error == ConfigError::Ok);
  TEST_ASSERT_EQUAL_STRING("lampa", g_cfg.ch[0].id);
  TEST_ASSERT_EQUAL_STRING("lampa-3", g_cfg.ch[1].id);
  TEST_ASSERT_EQUAL_STRING("lampa-2", g_cfg.ch[2].id);
  TEST_ASSERT_EQUAL_STRING("kanal", g_cfg.ch[3].id);
  TEST_ASSERT_TRUE(channel_error(R"({"id":"","dir":"in"})") == ConfigError::IdInvalid);
}

// Checks: pause of an input - messages ignored, no timeout, not counted as "no data", the window
// restarts at the resume.
void test_paused_input_decisions()
{
  Channel ch;
  ch.dir = Dir::In;
  InputState s;
  TEST_ASSERT_TRUE(input_takes_message(ch, true));
  TEST_ASSERT_FALSE(input_takes_message(ch, false));
  TEST_ASSERT_TRUE(counts_no_data(ch, true, s));
  ch.paused = true;
  TEST_ASSERT_FALSE(input_takes_message(ch, true));
  TEST_ASSERT_FALSE(counts_no_data(ch, true, s));
  ch.paused = false;
  input_received(s, 1000);
  TEST_ASSERT_FALSE(counts_no_data(ch, true, s));
  // Paused for longer than the timeout: no "no data".
  TEST_ASSERT_TRUE(input_tick(s, 20000, 10, true) == InputEvent::None);
  TEST_ASSERT_TRUE(s.has_value);
  // Resumed at 20 s: the window counts from there (10 s exactly is still data, 10.001 s is not).
  input_resume(s, 20000);
  TEST_ASSERT_TRUE(input_tick(s, 30000, 10) == InputEvent::None);
  TEST_ASSERT_TRUE(input_tick(s, 30001, 10) == InputEvent::NoData);
  // A channel without a value stays without data after a resume.
  InputState empty;
  input_resume(empty, 5000);
  TEST_ASSERT_FALSE(empty.has_value);
  Channel out;
  out.dir = Dir::Out;
  TEST_ASSERT_FALSE(input_takes_message(out, true));
  TEST_ASSERT_FALSE(counts_no_data(out, true, s));
}

// Checks: every non-paused input is subscribed, bound or not (an unbound one with its own topic only, the
// default topic needs a port); outputs and paused inputs are not; an unbound input is decoded by its type
// and only a bound one drives its port (operator's board: unbound inputs never showed a value).
void test_unbound_input_subscription()
{
  Channel ch;
  ch.dir = Dir::In;
  std::snprintf(ch.topic, sizeof ch.topic, "%s", "dom/temp");
  TEST_ASSERT_TRUE(input_records_message(ch));
  TEST_ASSERT_EQUAL_STRING("dom/temp", subscription_topic(ch, false, ""));
  TEST_ASSERT_EQUAL_STRING("panel/x/din0", subscription_topic(ch, true, "panel/x/din0"));
  TEST_ASSERT_EQUAL_STRING("", subscription_topic(ch, true, nullptr));
  TEST_ASSERT_FALSE(input_takes_message(ch, false)); // unbound: shown, not delivered to a port
  TEST_ASSERT_TRUE(input_takes_message(ch, true));
  Channel no_topic;
  no_topic.dir = Dir::In;
  TEST_ASSERT_EQUAL_STRING("", subscription_topic(no_topic, false, ""));
  ch.paused = true;
  TEST_ASSERT_FALSE(input_records_message(ch));
  TEST_ASSERT_EQUAL_STRING("", subscription_topic(ch, false, ""));
  TEST_ASSERT_EQUAL_STRING("", subscription_topic(ch, true, "panel/x/din0"));
  Channel out;
  out.dir = Dir::Out;
  std::snprintf(out.topic, sizeof out.topic, "%s", "dom/lamp");
  TEST_ASSERT_FALSE(input_records_message(out));
  TEST_ASSERT_EQUAL_STRING("", subscription_topic(out, false, ""));
  // Decoding target: the port for a bound channel, the type for an unbound one.
  Channel bin;
  bin.dir = Dir::In;
  bin.type = ChanType::Binary;
  TEST_ASSERT_TRUE(input_target(bin, false, false) == Target::Binary);
  TEST_ASSERT_TRUE(input_target(bin, true, false) == Target::Number);
  bin.type = ChanType::Auto;
  TEST_ASSERT_TRUE(input_target(bin, false, true) == Target::Number);
  TEST_ASSERT_TRUE(input_target(bin, true, true) == Target::Binary);
  bin.type = ChanType::Temperature;
  TEST_ASSERT_TRUE(input_target(bin, false, false) == Target::Number);
  // Range: the port's when bound, none when unbound (30.3 from {"temp":30.3} was refused on the board).
  const Range port{-55.0, 125.0};
  const Range bound_range = input_range(true, port);
  TEST_ASSERT_TRUE(bound_range.min == -55.0 && bound_range.max == 125.0);
  const Range free_range = input_range(false, Range{});
  Decoded d;
  TEST_ASSERT_TRUE(decode_payload("{\"temp\":30.3}", 13, "temp", Target::Number, free_range, 256, nullptr, d) ==
                   DecodeError::Ok);
  TEST_ASSERT_TRUE(d.number > 30.29 && d.number < 30.31);
  TEST_ASSERT_TRUE(decode_payload("{\"temp\":30.3}", 13, "temp", Target::Number, Range{}, 256, nullptr, d) ==
                   DecodeError::OutOfRange);
}

// Checks: only a connection parameter restarts the client; the "no data" time and the channels are not
// parameters (a channel file save never restarts the client, operator's board 0.1.261).
void test_connection_changed_only_for_connection_params()
{
  ConnectionParams a;
  a.uri = "mqtt://10.0.0.2";
  a.user = "u";
  a.pass = "p";
  a.client_id = "panel";
  a.status_topic = "panel/status";
  a.keepalive_s = 60;
  ConnectionParams b = a;
  TEST_ASSERT_FALSE(connection_changed(a, b));
  b.uri = "mqtt://10.0.0.3";
  TEST_ASSERT_TRUE(connection_changed(a, b));
  b = a;
  b.pass = "q";
  TEST_ASSERT_TRUE(connection_changed(a, b));
  b = a;
  b.client_id = "other";
  TEST_ASSERT_TRUE(connection_changed(a, b));
  b = a;
  b.status_topic = "other/status";
  TEST_ASSERT_TRUE(connection_changed(a, b));
  b = a;
  b.keepalive_s = 30;
  TEST_ASSERT_TRUE(connection_changed(a, b));
  b = a;
  b.verify = 2;
  TEST_ASSERT_TRUE(connection_changed(a, b));
  b = a;
  b.tls = true;
  TEST_ASSERT_TRUE(connection_changed(a, b));
  b = a;
  b.user = nullptr;
  a.user = "";
  TEST_ASSERT_FALSE(connection_changed(a, b));
  // The client while running keeps going: no restart request, nothing to do.
  ClientInputs in;
  in.enabled = true;
  in.settings_valid = true;
  in.network_up = true;
  in.running = true;
  in.restart = connection_changed(a, a);
  TEST_ASSERT_TRUE(client_action(in) == ClientAction::None);
}

// Checks: pause of an output - nothing due while paused (also forced), the resume publishes once.
void test_paused_output_decisions()
{
  OutputState s;
  TEST_ASSERT_FALSE(output_due(s, "1", false, true));
  TEST_ASSERT_FALSE(output_due(s, "1", true, true));
  output_sent(s, "1");
  TEST_ASSERT_FALSE(output_due(s, "1", false, false));
  output_resume(s);
  TEST_ASSERT_TRUE(output_due(s, "1", false, false)); // same value, published once
  output_sent(s, "1");
  TEST_ASSERT_FALSE(output_due(s, "1", false, false));
}

// Checks: output payloads - plain, one level, nested; binary as a JSON boolean, a number as a JSON
// number; too small a buffer gives nothing; the longest path fits out_payload_max().
void test_output_json_payloads()
{
  char out[kOutPayloadMax + 1];
  TEST_ASSERT_TRUE(format_output(true, 1, "", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("1", out);
  TEST_ASSERT_TRUE(format_output(true, 0, nullptr, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("0", out);
  TEST_ASSERT_TRUE(format_output(false, 2.5, "", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("2.5", out);
  TEST_ASSERT_TRUE(format_output(true, 1, "state", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(R"({"state":true})", out);
  TEST_ASSERT_TRUE(format_output(true, 0, "state", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(R"({"state":false})", out);
  TEST_ASSERT_TRUE(format_output(true, 1, "relay.state", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(R"({"relay":{"state":true}})", out);
  TEST_ASSERT_TRUE(format_output(false, -0.5, "a.b.value", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(R"({"a":{"b":{"value":-0.5}}})", out);
  TEST_ASSERT_TRUE(format_output(false, 7.996, "v", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(R"({"v":8})", out);
  // The JSON parses back to the value.
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, R"({"relay":{"state":true}})") == DeserializationError::Ok);
  TEST_ASSERT_TRUE(format_output(true, 1, "relay.state", out, sizeof out));
  TEST_ASSERT_TRUE(deserializeJson(doc, out) == DeserializationError::Ok);
  TEST_ASSERT_TRUE(doc["relay"]["state"].as<bool>());
  // Exactly the length fits; one byte less does not.
  TEST_ASSERT_TRUE(format_output(true, 1, "state", out, std::strlen(R"({"state":true})") + 1));
  TEST_ASSERT_FALSE(format_output(true, 1, "state", out, std::strlen(R"({"state":true})")));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_FALSE(format_output(false, 10, "", out, 2));
  // Longest path of 32 characters (16 one-letter levels) with the longest number.
  const char *deep = "a.b.c.d.e.f.g.h.i.j.k.l.m.n.o.pq";
  TEST_ASSERT_EQUAL_UINT32(32, std::strlen(deep));
  char big[out_payload_max(32) + 1];
  TEST_ASSERT_TRUE(format_output(false, -123456789012.25, deep, big, sizeof big));
  TEST_ASSERT_TRUE(std::strlen(big) <= out_payload_max(32));
  // 16 levels are over the default nesting limit of ArduinoJson (10); the broker side has its own.
  TEST_ASSERT_TRUE(deserializeJson(doc, big, DeserializationOption::NestingLimit(20)) == DeserializationError::Ok);
  TEST_ASSERT_TRUE(out_payload_max(kFieldCap) == kOutPayloadMax);
}

// Checks: 16 channels at every maximum length (names and topics of characters JSON escapes) are written
// within config_text_max() and parse back equal.
void test_config_max_size_fits()
{
  static Config max;
  config_defaults(max);
  for (uint8_t i = 0; i < kNamed.max_channels; ++i)
  {
    Channel &ch = max.ch[i];
    std::snprintf(ch.id, sizeof ch.id, "channel-%08u", static_cast<unsigned>(i));
    std::memset(ch.name, '"', kNamed.name_max);
    std::memset(ch.topic, '\\', kNamed.topic_max);
    std::memset(ch.field, 'f', kNamed.field_max);
    ch.dir = i % 2 == 0 ? Dir::In : Dir::Out;
    ch.type = i % 2 == 0 ? ChanType::Temperature : ChanType::Number;
    ch.paused = true;
  }
  max.count = static_cast<uint8_t>(kNamed.max_channels);
  std::memset(max.name, '"', kNameMax);
  const std::size_t bound = config_text_max(kNamed, std::strlen(kBoard));
  static char text[16384];
  TEST_ASSERT_TRUE(bound + 1 <= sizeof text);
  JsonDocument scratch;
  const std::size_t n = write_config(max, kBoard, scratch, text, bound + 1);
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_TRUE(n <= bound);
  const ConfigResult r = parse_named(text);
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(r.error));
  TEST_ASSERT_TRUE(config_equal(max, g_cfg));
}

// Checks: the MQTT file limit of every board (board_spec BufferLimits::mqtt_file_bytes) holds the largest file of its
// channel count with the board id (the topic, field and name limits of app_config.h: 96, 32, 32), and a full file of
// the KC868-A8 (4 channels at every maximum) is written within its 2 KB and parses back equal.
void test_board_mqtt_file_limits()
{
  const board_model::BoardSpec *specs[] = { &board_spec::esp32s3_devkit::kSpec, &board_spec::kc868_a8::kSpec,
                                           &board_spec::waveshare_s3_lcd43::kSpec };
  for (const board_model::BoardSpec *spec : specs)
  {
    const Limits l{spec->limits.mqtt_channels, 96, 32, 32};
    TEST_ASSERT_TRUE(config_text_max(l, std::strlen(spec->id)) + 1 <= spec->limits.buffers.mqtt_file_bytes);
  }
  TEST_ASSERT_EQUAL_UINT32(2048u, board_spec::kc868_a8::kSpec.limits.buffers.mqtt_file_bytes);
  TEST_ASSERT_EQUAL_UINT32(8192u, board_spec::esp32s3_devkit::kSpec.limits.buffers.mqtt_file_bytes);
  const Limits kc{board_spec::kc868_a8::kSpec.limits.mqtt_channels, 96, 32, 32};
  static Config max;
  config_defaults(max);
  for (uint8_t i = 0; i < kc.max_channels; ++i)
  {
    Channel &ch = max.ch[i];
    std::snprintf(ch.id, sizeof ch.id, "channel-%08u", static_cast<unsigned>(i));
    std::memset(ch.name, '"', kc.name_max);
    std::memset(ch.topic, '\\', kc.topic_max);
    std::memset(ch.field, 'f', kc.field_max);
    ch.dir = i % 2 == 0 ? Dir::In : Dir::Out;
    ch.type = i % 2 == 0 ? ChanType::Temperature : ChanType::Number;
    ch.paused = true;
  }
  max.count = static_cast<uint8_t>(kc.max_channels);
  std::memset(max.name, '"', kNameMax);
  static char text[board_spec::kc868_a8::kSpec.limits.buffers.mqtt_file_bytes];
  JsonDocument scratch;
  const std::size_t n = write_config(max, board_spec::kc868_a8::kSpec.id, scratch, text, sizeof text);
  TEST_ASSERT_TRUE(n > 0);
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, text) == DeserializationError::Ok);
  static Config back;
  const ConfigResult r = parse_config(doc.as<JsonVariantConst>(), board_spec::kc868_a8::kSpec.id, kc, back);
  TEST_ASSERT_EQUAL_UINT8(0, static_cast<uint8_t>(r.error));
  TEST_ASSERT_TRUE(config_equal(max, back));
}

// Checks: the texts config_text_max() counts at two bytes or less per byte never need the 6-byte "\u00XX" JSON
// escape: names and topics refuse C0, DEL and C1 controls, field paths and ids refuse '"' and '\\'.
void test_config_escape_sets()
{
  TEST_ASSERT_FALSE(mqtt_model::display_name_valid("a\x01b", 32));
  TEST_ASSERT_FALSE(mqtt_model::display_name_valid("a\x7f", 32));
  TEST_ASSERT_FALSE(mqtt_model::display_name_valid("a\xc2\x85", 32));
  TEST_ASSERT_TRUE(mqtt_model::display_name_valid("a\"\\b", 32));
  TEST_ASSERT_FALSE(mqtt_model::topic_valid("a/\x1f", 64));
  TEST_ASSERT_FALSE(mqtt_model::field_path_valid("a\"b", 32));
  TEST_ASSERT_FALSE(mqtt_model::field_path_valid("a\\b", 32));
  TEST_ASSERT_TRUE(mqtt_model::field_path_valid("a.b_c-1", 32));
}

// Checks: the diff by id - unchanged (Same), name or pause only (Meta, resumed), changed, added, removed.
void test_config_diff()
{
  TEST_ASSERT_TRUE(parse_named(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"same","dir":"in"},{"id":"meta","dir":"out","paused":true},{"id":"chg","dir":"in","field":"a"},
      {"id":"gone","dir":"in"},{"id":"typ","dir":"in"}]})").error == ConfigError::Ok);
  static Config cur;
  cur = g_cfg;
  TEST_ASSERT_TRUE(parse_named(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"new","dir":"out"},{"id":"chg","dir":"in","field":"b"},{"id":"meta","name":"Nazwa","dir":"out"},
      {"id":"same","dir":"in"},{"id":"typ","dir":"in","type":"binary"}]})").error == ConfigError::Ok);
  g_next = g_cfg;
  static ConfigDiff d;
  config_diff(cur, g_next, d);
  TEST_ASSERT_TRUE(d.plan[0].change == ChannelChange::Added);
  TEST_ASSERT_TRUE(d.plan[1].change == ChannelChange::Changed);
  TEST_ASSERT_TRUE(d.plan[2].change == ChannelChange::Meta);
  TEST_ASSERT_EQUAL_UINT8(1, d.plan[2].from);
  TEST_ASSERT_TRUE(d.plan[2].resumed);
  TEST_ASSERT_TRUE(d.plan[3].change == ChannelChange::Same);
  TEST_ASSERT_EQUAL_UINT8(0, d.plan[3].from);
  TEST_ASSERT_FALSE(d.plan[3].resumed);
  TEST_ASSERT_TRUE(d.plan[4].change == ChannelChange::Changed); // type changes the work
  TEST_ASSERT_TRUE(d.kept[0]);
  TEST_ASSERT_TRUE(d.kept[1]);
  TEST_ASSERT_FALSE(d.kept[2]); // changed
  TEST_ASSERT_FALSE(d.kept[3]); // removed
  TEST_ASSERT_FALSE(d.kept[4]); // changed
  TEST_ASSERT_EQUAL_UINT8(2, d.kept_count);
  TEST_ASSERT_EQUAL_UINT8(3, d.removed);
  // Pausing a running channel is Meta without a resume.
  config_diff(g_next, cur, d);
  TEST_ASSERT_TRUE(d.plan[1].change == ChannelChange::Meta);
  TEST_ASSERT_FALSE(d.plan[1].resumed);
  // The same configuration: everything kept.
  config_diff(cur, cur, d);
  for (uint8_t i = 0; i < cur.count; ++i)
  {
    TEST_ASSERT_TRUE(d.plan[i].change == ChannelChange::Same);
    TEST_ASSERT_EQUAL_UINT8(i, d.plan[i].from);
  }
  TEST_ASSERT_EQUAL_UINT8(0, d.removed);
}

// Pausing a running channel sets `paused` of its plan (and not `resumed`); a resume sets only `resumed`; a
// channel paused before and after has neither.
void test_config_diff_marks_newly_paused()
{
  TEST_ASSERT_TRUE(parse_named(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"a","dir":"in"},{"id":"b","dir":"in","paused":true},{"id":"c","dir":"in","paused":true}]})").error ==
                   ConfigError::Ok);
  static Config cur;
  cur = g_cfg;
  TEST_ASSERT_TRUE(parse_named(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"a","dir":"in","paused":true},{"id":"b","dir":"in"},{"id":"c","dir":"in","paused":true}]})").error ==
                   ConfigError::Ok);
  static ConfigDiff d;
  config_diff(cur, g_cfg, d);
  TEST_ASSERT_TRUE(d.plan[0].change == ChannelChange::Meta);
  TEST_ASSERT_TRUE(d.plan[0].paused);
  TEST_ASSERT_FALSE(d.plan[0].resumed);
  TEST_ASSERT_TRUE(d.plan[1].resumed);
  TEST_ASSERT_FALSE(d.plan[1].paused);
  TEST_ASSERT_TRUE(d.plan[2].change == ChannelChange::Same);
  TEST_ASSERT_FALSE(d.plan[2].paused);
  TEST_ASSERT_FALSE(d.plan[2].resumed);
}

// Posts a value at `now_ms` the way the plugin does: the reports, then the record of the post.
SensorReport post_sensor_value(SensorLink &l, InputState &s, uint32_t now_ms)
{
  input_received(s, now_ms);
  const SensorReport r = sensor_value_report(l);
  sensor_value_sent(l);
  return r;
}

// The first value of a sensor carries the identity and the connect report; the next one neither.
void test_sensor_first_value_ident_and_connect()
{
  SensorLink l;
  InputState s;
  SensorReport r = post_sensor_value(l, s, 1000);
  TEST_ASSERT_TRUE(r.ident);
  TEST_ASSERT_TRUE(r.connect);
  TEST_ASSERT_FALSE(r.disconnect);
  r = post_sensor_value(l, s, 2000);
  TEST_ASSERT_FALSE(r.ident);
  TEST_ASSERT_FALSE(r.connect);
}

// A value the queue refused is not recorded: the next try carries the same reports.
void test_sensor_refused_value_keeps_reports()
{
  SensorLink l;
  const SensorReport first = sensor_value_report(l);
  const SensorReport again = sensor_value_report(l);
  TEST_ASSERT_TRUE(first.connect && again.connect);
  TEST_ASSERT_TRUE(first.ident && again.ident);
  TEST_ASSERT_FALSE(l.told);
}

// The 240 s timeout (settings mqtt_timeout_s default, D-41): exactly 240 s after the last value is still data; one
// millisecond later exactly one disconnect report; later ticks report nothing more.
void test_sensor_timeout_boundary_one_disconnect()
{
  SensorLink l;
  InputState s;
  post_sensor_value(l, s, 1000);
  TEST_ASSERT_FALSE(sensor_tick(l, s, 241000, 240, false).disconnect);
  TEST_ASSERT_TRUE(l.told);
  const SensorReport r = sensor_tick(l, s, 241001, 240, false);
  TEST_ASSERT_TRUE(r.disconnect);
  TEST_ASSERT_TRUE(l.lost);
  TEST_ASSERT_FALSE(l.alive);
  TEST_ASSERT_FALSE(sensor_tick(l, s, 241002, 240, false).disconnect);
  TEST_ASSERT_FALSE(sensor_tick(l, s, 900000, 240, false).disconnect);
}

// After a loss the next value connects exactly once and clears "lost"; no identity again (same object).
void test_sensor_return_one_connect()
{
  SensorLink l;
  InputState s;
  post_sensor_value(l, s, 1000);
  sensor_tick(l, s, 300000, 240, false);
  SensorReport r = post_sensor_value(l, s, 310000);
  TEST_ASSERT_TRUE(r.connect);
  TEST_ASSERT_FALSE(r.ident);
  TEST_ASSERT_FALSE(l.lost);
  r = post_sensor_value(l, s, 311000);
  TEST_ASSERT_FALSE(r.connect);
}

// A sensor never heard from: the timeout reports nothing, a pause reports nothing.
void test_sensor_never_heard_no_disconnect()
{
  SensorLink l;
  InputState s;
  TEST_ASSERT_FALSE(sensor_tick(l, s, 900000, 240, false).disconnect);
  TEST_ASSERT_FALSE(l.lost);
  TEST_ASSERT_FALSE(sensor_pause(l).disconnect);
  TEST_ASSERT_FALSE(l.lost);
}

// Timeout 0 = never lost.
void test_sensor_timeout_zero_never_lost()
{
  SensorLink l;
  InputState s;
  post_sensor_value(l, s, 1000);
  TEST_ASSERT_FALSE(sensor_tick(l, s, 0xF0000000u, 0, false).disconnect);
  TEST_ASSERT_TRUE(l.told);
}

// A pause disconnects a connected sensor once (paused, not lost); while paused the timeout reports nothing;
// after the resume the window starts again and the next value connects once.
void test_sensor_pause_disconnects_resume_connects()
{
  SensorLink l;
  InputState s;
  post_sensor_value(l, s, 1000);
  SensorReport r = sensor_pause(l);
  TEST_ASSERT_TRUE(r.disconnect);
  TEST_ASSERT_FALSE(l.lost);
  TEST_ASSERT_FALSE(sensor_pause(l).disconnect);
  TEST_ASSERT_FALSE(sensor_tick(l, s, 900000, 240, true).disconnect);
  input_resume(s, 900000);
  // The resumed window: nothing at 240 s, and no second disconnect after it either (already ended).
  TEST_ASSERT_FALSE(sensor_tick(l, s, 1140000, 240, false).disconnect);
  TEST_ASSERT_FALSE(sensor_tick(l, s, 1140001, 240, false).disconnect);
  r = post_sensor_value(l, s, 1200000);
  TEST_ASSERT_TRUE(r.connect);
  TEST_ASSERT_FALSE(r.ident);
}

// A Lua load (or a new object): identity and connect again with the replayed value, only while the channel
// delivers; a paused or lost sensor is not replayed.
void test_sensor_reset_replay_only_alive()
{
  SensorLink l;
  InputState s;
  post_sensor_value(l, s, 1000);
  sensor_reset(l);
  TEST_ASSERT_TRUE(sensor_replay(l));
  const SensorReport r = sensor_value_report(l);
  TEST_ASSERT_TRUE(r.ident);
  TEST_ASSERT_TRUE(r.connect);
  sensor_pause(l);
  sensor_reset(l);
  TEST_ASSERT_FALSE(sensor_replay(l));
  SensorLink lost;
  InputState s2;
  post_sensor_value(lost, s2, 1000);
  sensor_tick(lost, s2, 300000, 240, false);
  sensor_reset(lost);
  TEST_ASSERT_FALSE(sensor_replay(lost));
}

// Checks: the type against the bound port, alone and through binding_issue.
void test_type_fits_ports()
{
  using grenton::devices::ValueKind;
  TEST_ASSERT_TRUE(type_fits(ChanType::Auto, PortRole::NumberIn, ValueKind::Temperature));
  TEST_ASSERT_TRUE(type_fits(ChanType::Binary, PortRole::BinaryIn, ValueKind::None));
  TEST_ASSERT_TRUE(type_fits(ChanType::Binary, PortRole::BinaryOut, ValueKind::None));
  TEST_ASSERT_FALSE(type_fits(ChanType::Binary, PortRole::NumberIn, ValueKind::AnalogIn));
  TEST_ASSERT_TRUE(type_fits(ChanType::Temperature, PortRole::NumberIn, ValueKind::Temperature));
  TEST_ASSERT_FALSE(type_fits(ChanType::Temperature, PortRole::NumberIn, ValueKind::Light));
  TEST_ASSERT_TRUE(type_fits(ChanType::Light, PortRole::NumberIn, ValueKind::Light));
  TEST_ASSERT_TRUE(type_fits(ChanType::Analog, PortRole::NumberIn, ValueKind::AnalogIn));
  TEST_ASSERT_FALSE(type_fits(ChanType::Analog, PortRole::BinaryIn, ValueKind::None));
  TEST_ASSERT_TRUE(type_fits(ChanType::Number, PortRole::NumberOut, ValueKind::AnalogOut));
  TEST_ASSERT_FALSE(type_fits(ChanType::Number, PortRole::BinaryOut, ValueKind::None));
  TEST_ASSERT_TRUE(parse_named(R"({"type":"mqtt","name":"M","schema":1,"board":"test-board","channels":[
      {"id":"t","dir":"in","type":"temperature"},{"id":"b","dir":"out","type":"binary"}]})").error ==
                   ConfigError::Ok);
  using plugins::BindingIssue;
  TEST_ASSERT_TRUE(binding_issue("mqtt/t", PortRole::NumberIn, g_cfg, true, ValueKind::Temperature) ==
                   BindingIssue::None);
  TEST_ASSERT_TRUE(binding_issue("mqtt/t", PortRole::NumberIn, g_cfg, true, ValueKind::AnalogIn) ==
                   BindingIssue::KindMismatch);
  TEST_ASSERT_TRUE(binding_issue("mqtt/t", PortRole::BinaryIn, g_cfg, true, ValueKind::None) ==
                   BindingIssue::KindMismatch);
  TEST_ASSERT_TRUE(binding_issue("mqtt/b", PortRole::BinaryOut, g_cfg, true) == BindingIssue::None);
  TEST_ASSERT_TRUE(binding_issue("mqtt/b", PortRole::NumberOut, g_cfg, true, ValueKind::AnalogOut) ==
                   BindingIssue::KindMismatch);
}

// Checks: the reverse lookup finds the first port naming a channel in any module, whatever its kind.
void test_find_channel_port()
{
  static grenton::devices::OutputModule mods[3];
  // Port rows of the three modules (the snapshot owns them on the panel; six ports each here).
  static grenton::devices::Target rows[3][6];
  for (int i = 0; i < 3; ++i)
  {
    mods[i] = grenton::devices::OutputModule{};
    std::memset(rows[i], 0, sizeof rows[i]);
    mods[i].target = rows[i];
    mods[i].port_count = 6;
  }
  mods[0].sn = 111;
  std::snprintf(mods[0].target[2], sizeof mods[0].target[2], "%s", "esp32/gpio6");
  mods[1].sn = 222;
  std::snprintf(mods[1].target[0], sizeof mods[1].target[0], "%s", "mqtt/lampa-2");
  std::snprintf(mods[1].target[5], sizeof mods[1].target[5], "%s", "mqtt/lampa");
  mods[2].sn = 333;
  std::snprintf(mods[2].target[1], sizeof mods[2].target[1], "%s", "mqtt/lampa");
  PortLink l = find_channel_port(mods, 3, "lampa");
  TEST_ASSERT_TRUE(l.found);
  TEST_ASSERT_EQUAL_UINT8(1, l.module);
  TEST_ASSERT_EQUAL_UINT32(222, l.sn);
  TEST_ASSERT_EQUAL_UINT8(5, l.position);
  l = find_channel_port(mods, 3, "lampa-2");
  TEST_ASSERT_TRUE(l.found);
  TEST_ASSERT_EQUAL_UINT8(0, l.position);
  TEST_ASSERT_FALSE(find_channel_port(mods, 3, "gpio6").found);
  TEST_ASSERT_FALSE(find_channel_port(mods, 3, "inny").found);
  TEST_ASSERT_FALSE(find_channel_port(mods, 1, "lampa").found); // only the first module searched
  TEST_ASSERT_FALSE(find_channel_port(nullptr, 3, "lampa").found);
}

// Checks: units of the value kinds.
void test_value_units()
{
  using grenton::devices::ValueKind;
  TEST_ASSERT_EQUAL_STRING("°C", value_unit(ValueKind::Temperature));
  TEST_ASSERT_EQUAL_STRING("%", value_unit(ValueKind::Light));
  TEST_ASSERT_EQUAL_STRING("V", value_unit(ValueKind::AnalogIn));
  TEST_ASSERT_EQUAL_STRING("V", value_unit(ValueKind::AnalogOut));
  TEST_ASSERT_EQUAL_STRING("", value_unit(ValueKind::None));
}

// --- Dashboard ---

// Checks: health levels.
void test_health_levels()
{
  HealthInput in;
  TEST_ASSERT_TRUE(health_level(in) == Level::Off);
  in.enabled = true;
  TEST_ASSERT_TRUE(health_level(in) == Level::Err);
  in.settings_valid = true;
  TEST_ASSERT_TRUE(health_level(in) == Level::Err); // not connected
  in.connected = true;
  TEST_ASSERT_TRUE(health_level(in) == Level::Ok);
  in.tls_insecure = true;
  TEST_ASSERT_TRUE(health_level(in) == Level::Warn);
  in.tls_insecure = false;
  in.decode_errors = 1;
  TEST_ASSERT_TRUE(health_level(in) == Level::Warn);
  in.decode_errors = 0;
  in.no_data = 1;
  TEST_ASSERT_TRUE(health_level(in) == Level::Warn);
  in.no_data = 0;
  in.config_ok = false;
  TEST_ASSERT_TRUE(health_level(in) == Level::Warn);
  TEST_ASSERT_EQUAL_STRING("warn", level_name(Level::Warn));
}

// Owned-by-another-plugin check over a list of ids (Z-863 A4-02); nullptr = plugin absent.
void test_target_in_any_plugin()
{
  const char *const ids[] = {"mqtt", "onewire", "modbus", nullptr};
  TEST_ASSERT_TRUE(plugins::target_in_any_plugin("modbus/x", ids, 4));
  TEST_ASSERT_TRUE(plugins::target_in_any_plugin("mqtt/x", ids, 4));
  TEST_ASSERT_TRUE(plugins::target_in_any_plugin("onewire/x", ids, 4));
  TEST_ASSERT_FALSE(plugins::target_in_any_plugin("esp32/gpio4", ids, 4));
  TEST_ASSERT_FALSE(plugins::target_in_any_plugin("foo/x", ids, 4));
  TEST_ASSERT_FALSE(plugins::target_in_any_plugin("modbus/x", ids, 2));
  TEST_ASSERT_FALSE(plugins::target_in_any_plugin("modbus/x", nullptr, 4));
  TEST_ASSERT_FALSE(plugins::target_in_any_plugin(nullptr, ids, 4));
}

// Runs every test of this file.
// format_output: NaN and inf refused (binary and number, with and without a path), output empty.
void test_format_output_non_finite()
{
  char out[64] = "x";
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  TEST_ASSERT_FALSE(format_output(true, nan, "", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_FALSE(format_output(false, nan, "state", out, sizeof out));
  TEST_ASSERT_FALSE(format_output(false, inf, "", out, sizeof out));
  TEST_ASSERT_FALSE(format_output(true, -inf, "relay.state", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
}

// ArduinoJson allocator that never has memory: a document filled with it overflows.
struct NoMemory : ArduinoJson::Allocator
{
  // Always out of memory.
  void *allocate(size_t) override
  {
    return nullptr;
  }
  // Nothing was ever allocated.
  void deallocate(void *) override
  {
  }
  // Always out of memory.
  void *reallocate(void *, size_t) override
  {
    return nullptr;
  }
};

// fill_config gives the document write_config serialises (Z-743: the backup writes it into its reply).
void test_config_fill_matches_write()
{
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ConfigError::Ok),
                          static_cast<uint8_t>(parse(R"({"type":"mqtt","name":"MQTT","schema":1,"board":"test-board",
      "channels":[{"id":"t","dir":"in","field":"temp"},{"id":"l","dir":"out","field":"x"}]})").error));
  JsonDocument scratch;
  char text[512];
  const std::size_t n = write_config(g_cfg, kBoard, scratch, text, sizeof text);
  TEST_ASSERT_TRUE(n > 0);
  JsonDocument filled;
  TEST_ASSERT_TRUE(fill_config(g_cfg, kBoard, filled));
  char again[512];
  TEST_ASSERT_EQUAL_UINT(n, serializeJson(filled, again, sizeof again));
  TEST_ASSERT_EQUAL_STRING(text, again);
  // Out of memory: the fill fails and nothing is written; no room: nothing written.
  NoMemory none;
  JsonDocument empty(&none);
  TEST_ASSERT_FALSE(fill_config(g_cfg, kBoard, empty));
  TEST_ASSERT_EQUAL_UINT(0, write_config(g_cfg, kBoard, empty, text, sizeof text));
  TEST_ASSERT_EQUAL_UINT(0, write_config(g_cfg, kBoard, scratch, text, 0));
}

// Checks: the text and topic builders refuse a null or zero-size output buffer and leave a given buffer untouched.
void test_text_builders_no_buffer()
{
  char buf[4] = {'a', 'b', 'c', '\0'};
  TEST_ASSERT_EQUAL_STRING("", topic_error_text(TopicError::Empty, 10, nullptr, 8));
  TEST_ASSERT_EQUAL_STRING("", topic_error_text(TopicError::Empty, 10, buf, 0));
  TEST_ASSERT_FALSE(effective_prefix(nullptr, 8, "/p", "h"));
  TEST_ASSERT_FALSE(effective_prefix(buf, 0, "/p", "h"));
  TEST_ASSERT_FALSE(port_topic(nullptr, 8, "/p", 1, "DOU1", true));
  TEST_ASSERT_FALSE(port_topic(buf, 0, "/p", 1, "DOU1", true));
  TEST_ASSERT_FALSE(status_topic(nullptr, 8, "/p"));
  TEST_ASSERT_FALSE(status_topic(buf, 0, "/p"));
  TEST_ASSERT_EQUAL_STRING("abc", buf);
}

// Test runner.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_board_mqtt_file_limits);
  RUN_TEST(test_data_kind);
  RUN_TEST(test_gate_filters);
  RUN_TEST(test_gate_subscription_changed);
  RUN_TEST(test_outbox_post_check);
  RUN_TEST(test_outbox_take);
  RUN_TEST(test_prefixes_overlap);
  RUN_TEST(test_prefix_rules);
  RUN_TEST(test_prefix_normalize);
  RUN_TEST(test_topic_accepts_mqtt_311_topics);
  RUN_TEST(test_topic_rejects_wildcards_and_controls);
  RUN_TEST(test_topic_rejects_bad_utf8);
  RUN_TEST(test_topic_length_in_bytes);
  RUN_TEST(test_topic_error_texts);
  RUN_TEST(test_config_topic_reason_and_text);
  RUN_TEST(test_client_id_rules);
  RUN_TEST(test_field_path_rules);
  RUN_TEST(test_default_prefix_and_topics);
  RUN_TEST(test_topic_buffer_limits);
  RUN_TEST(test_ca_pem_check);
  RUN_TEST(test_config_parses_both_directions);
  RUN_TEST(test_config_fill_matches_write);
  RUN_TEST(test_config_channel_limit);
  RUN_TEST(test_config_topic_and_field_length_limits);
  RUN_TEST(test_config_rejects_bad_channels);
  RUN_TEST(test_config_timeout_limit_and_duplicate_id);
  RUN_TEST(test_config_old_channel_options_ignored);
  RUN_TEST(test_fixed_qos_is_zero);
  RUN_TEST(test_config_file_level_errors);
  RUN_TEST(test_config_write_and_read_back);
  RUN_TEST(test_config_defaults_and_names);
  RUN_TEST(test_binary_literals_bare);
  RUN_TEST(test_binary_literals_json_field);
  RUN_TEST(test_number_bare_and_json);
  RUN_TEST(test_number_rejects_non_numbers);
  RUN_TEST(test_number_ranges_per_kind);
  RUN_TEST(test_field_path_walk);
  RUN_TEST(test_payload_length_limits);
  RUN_TEST(test_payload_not_terminated);
  RUN_TEST(test_rate_meter_windows);
  RUN_TEST(test_input_timeout_boundary);
  RUN_TEST(test_output_payload_text);
  RUN_TEST(test_output_publish_on_change_only);
  RUN_TEST(test_delivery_binary_on_change_only);
  RUN_TEST(test_delivery_value_every_message_and_retry);
  RUN_TEST(test_delivery_replay_after_lua_load);
  RUN_TEST(test_client_action_table);
  RUN_TEST(test_error_classification);
  RUN_TEST(test_settings_error);
  RUN_TEST(test_port_roles);
  RUN_TEST(test_binding_issues);
  RUN_TEST(test_health_levels);
  RUN_TEST(test_config_legacy_file_loads_as_auto);
  RUN_TEST(test_config_new_fields_round_trip);
  RUN_TEST(test_config_name_rules);
  RUN_TEST(test_config_type_per_direction);
  RUN_TEST(test_channel_id_slug);
  RUN_TEST(test_channel_id_unique);
  RUN_TEST(test_config_generates_missing_ids);
  RUN_TEST(test_paused_input_decisions);
  RUN_TEST(test_paused_output_decisions);
  RUN_TEST(test_output_json_payloads);
  RUN_TEST(test_config_max_size_fits);
  RUN_TEST(test_config_escape_sets);
  RUN_TEST(test_config_diff);
  RUN_TEST(test_config_diff_marks_newly_paused);
  RUN_TEST(test_sensor_first_value_ident_and_connect);
  RUN_TEST(test_sensor_refused_value_keeps_reports);
  RUN_TEST(test_sensor_timeout_boundary_one_disconnect);
  RUN_TEST(test_sensor_return_one_connect);
  RUN_TEST(test_sensor_never_heard_no_disconnect);
  RUN_TEST(test_sensor_timeout_zero_never_lost);
  RUN_TEST(test_sensor_pause_disconnects_resume_connects);
  RUN_TEST(test_sensor_reset_replay_only_alive);
  RUN_TEST(test_type_fits_ports);
  RUN_TEST(test_find_channel_port);
  RUN_TEST(test_value_units);
  RUN_TEST(test_unbound_input_subscription);
  RUN_TEST(test_connection_changed_only_for_connection_params);
  RUN_TEST(test_format_output_non_finite);
  RUN_TEST(test_remaining_length_bytes);
  RUN_TEST(test_frame_max_and_board_buffers);
  RUN_TEST(test_session_memory);
  RUN_TEST(test_session_gate);
  RUN_TEST(test_session_gate_step);
  RUN_TEST(test_target_in_any_plugin);
  RUN_TEST(test_text_builders_no_buffer);
  return UNITY_END();
}
