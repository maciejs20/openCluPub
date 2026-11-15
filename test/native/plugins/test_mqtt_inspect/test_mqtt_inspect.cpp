// Purpose: host tests of the MQTT send budget, the live-test fixes of the run-time model and the field picker
// helpers (lib/plugins/mqtt_model mqtt_inspect.h, mqtt_runtime.h, mqtt_payload.h; docs/clu-plugins.md 12.5, 12.9),
// run on the PC: pio test -e native.  Covers the send latency before and after (a simulated loop over the send
// budget), the per-minute rate, repeated connections, the transport error causes, rejections that age out, the
// trailing line end and hexadecimal payloads, the copy of a message for the page, the JSON field paths, the text
// of a missing field, the listen filter, topic matching, the listen store and the session decisions.
#include <unity.h>

#include <ArduinoJson.h>

#include <cstdio>
#include <cstring>

#include "mqtt_config.h"
#include "mqtt_inspect.h"
#include "mqtt_payload.h"
#include "mqtt_runtime.h"

using namespace mqtt_model;

void setUp() {}
void tearDown() {}

namespace
{

// One simulated publishing loop setup: messages per loop, loop period, time per publish, time budget per loop.
struct LoopModel
{
  uint16_t per_loop;
  uint32_t period_ms;
  uint32_t cost_ms;
  uint32_t max_ms;
};

// Result of a simulated burst: time of the first and of the last message from the moment the burst was queued.
struct Drain
{
  uint32_t first_ms;
  uint32_t last_ms;
};

// Sends `messages` queued at time 0 with loops that start every `m.period_ms` (the first one at `m.period_ms`, the
// worst case of a change just after a loop; a loop that overran starts the next one late) and use the send budget
// the way the plugin does.
Drain drain(const LoopModel &m, uint32_t messages)
{
  Drain d{0, 0};
  uint32_t left = messages;
  bool first = true;
  uint32_t now = 0;
  for (uint32_t loop_start = m.period_ms; left > 0 && loop_start < 600000;
       loop_start = now > loop_start + m.period_ms ? now : loop_start + m.period_ms)
  {
    now = loop_start;
    SendBudget b = send_budget(now, m.per_loop, m.max_ms);
    while (left > 0 && send_allowed(b, now))
    {
      now += m.cost_ms;
      send_used(b);
      --left;
      if (first)
      {
        d.first_ms = now;
        first = false;
      }
      d.last_ms = now;
    }
  }
  return d;
}

// Decode of a bare payload text for a value port with range 0..100.
DecodeError bare_number(const char *text, double &out)
{
  Decoded d;
  const DecodeError e = decode_payload(text, std::strlen(text), "", Target::Number, Range{0, 100}, 256, nullptr, d);
  out = d.number;
  return e;
}

} // namespace

// --- Send latency (M01) ---

// Before: esp-mqtt sent one outbox item per client loop, which waited up to its 1 s read timeout when nothing came
// in (MQTT_POLL_READ_TIMEOUT_MS 1000): 21 mirror messages took 21 s, a single change up to 1 s.  Same model.
void test_latency_before_outbox_model()
{
  const LoopModel outbox{1, 1000, 1, 1000};
  const Drain one = drain(outbox, 1);
  const Drain burst = drain(outbox, 21);
  TEST_ASSERT_EQUAL_UINT32(1001, one.last_ms);
  TEST_ASSERT_EQUAL_UINT32(21001, burst.last_ms);
}

// After: the cluio loop (20 ms) publishes up to 8 messages itself: a change leaves within one loop (< 100 ms) and
// 21 messages within three loops (< 1 s).
void test_latency_after_send_budget()
{
  const LoopModel direct{8, 20, 1, 40};
  const Drain one = drain(direct, 1);
  const Drain burst = drain(direct, 21);
  TEST_ASSERT_EQUAL_UINT32(21, one.first_ms);
  TEST_ASSERT_TRUE(one.last_ms <= 100);
  TEST_ASSERT_EQUAL_UINT32(65, burst.last_ms); // loops at 20, 40, 60: 8 + 8 + 5 messages of 1 ms
  TEST_ASSERT_TRUE(burst.last_ms <= 1000);
  TEST_ASSERT_EQUAL_UINT32(3, burst_loops(21, 8));
}

// The time budget stops a loop whose socket writes are slow: the rest waits for the next loop (watchdog).
void test_send_budget_time_limit()
{
  SendBudget b = send_budget(1000, 8, 40);
  TEST_ASSERT_TRUE(send_allowed(b, 1000));
  TEST_ASSERT_TRUE(send_allowed(b, 1039));
  TEST_ASSERT_FALSE(send_allowed(b, 1040)); // exactly the budget: no more
  // 30 ms per write: two writes per loop (at 20 and 50 ms of the budget), the next loop starts after the overrun.
  const LoopModel slow{8, 20, 30, 40};
  TEST_ASSERT_EQUAL_UINT32(140, drain(slow, 4).last_ms); // loop at 20: 50, 80; loop at 80: 110, 140
}

// The message limit of the budget, its exhaustion and the wrap of the clock.
void test_send_budget_count_and_wrap()
{
  SendBudget b = send_budget(0xFFFFFFF0u, 2, 40);
  TEST_ASSERT_TRUE(send_allowed(b, 0x00000010u)); // 32 ms across the wrap
  send_used(b);
  send_used(b);
  TEST_ASSERT_FALSE(send_allowed(b, 0xFFFFFFF0u));
  send_used(b);
  TEST_ASSERT_EQUAL_UINT16(0, b.left);
  TEST_ASSERT_EQUAL_UINT32(0, burst_loops(5, 0));
  TEST_ASSERT_EQUAL_UINT32(1, burst_loops(8, 8));
  TEST_ASSERT_EQUAL_UINT32(2, burst_loops(9, 8));
}

// --- Rates (M05) ---

// A meter with a one-minute window counts the messages of the last whole minute.
void test_rate_per_minute()
{
  RateMeter m;
  m.window_ms = 60000;
  TEST_ASSERT_EQUAL_UINT32(0, rate_value(m, 0));
  rate_add(m, 5000, 1);
  rate_add(m, 30000, 1);
  rate_add(m, 59999, 1);
  TEST_ASSERT_EQUAL_UINT32(0, rate_value(m, 59999));
  TEST_ASSERT_EQUAL_UINT32(3, rate_value(m, 60000));
  TEST_ASSERT_EQUAL_UINT32(0, rate_value(m, 180000)); // a whole minute without messages
}

// --- Repeated connections (M04) ---

// Four connections within five minutes are flapping; three are not; an old one drops out of the window.
void test_flap_meter()
{
  FlapMeter m;
  TEST_ASSERT_FALSE(flap_active(m, 0, 300000, 4));
  flap_connected(m, 1000);
  flap_connected(m, 8000);
  flap_connected(m, 15000);
  TEST_ASSERT_FALSE(flap_active(m, 15000, 300000, 4));
  flap_connected(m, 22000);
  TEST_ASSERT_TRUE(flap_active(m, 22000, 300000, 4));
  TEST_ASSERT_TRUE(flap_active(m, 300999, 300000, 4));  // the fourth newest (1000) is 299.999 s old
  TEST_ASSERT_FALSE(flap_active(m, 301000, 300000, 4)); // exactly the window: out
}

// The ring keeps the newest kFlapMax connections; a request above kFlapMax is taken as kFlapMax.
void test_flap_meter_ring()
{
  FlapMeter m;
  for (uint32_t i = 0; i < 20; ++i)
  {
    flap_connected(m, i * 1000);
  }
  TEST_ASSERT_EQUAL_UINT8(kFlapMax, m.count);
  TEST_ASSERT_TRUE(flap_active(m, 19000, 8000, kFlapMax));   // 12000..19000: 8 within 8 s
  TEST_ASSERT_FALSE(flap_active(m, 20000, 8000, kFlapMax));  // the 8th newest (12000) is 8 s old
  TEST_ASSERT_TRUE(flap_active(m, 19000, 8000, 100));        // clamped to kFlapMax
}

// --- Transport errors (M02) ---

// A transport error is told apart by the socket detail: name, port, silence, else the generic cause; TLS first.
void test_classify_transport_detail()
{
  TransportDetail dns;
  dns.dns = true;
  TransportDetail refused;
  refused.refused = true;
  TransportDetail timeout;
  timeout.timeout = true;
  TEST_ASSERT_TRUE(classify_error(1, 0, false, dns) == LastError::Dns);
  TEST_ASSERT_TRUE(classify_error(1, 0, false, refused) == LastError::PortRefused);
  TEST_ASSERT_TRUE(classify_error(1, 0, false, timeout) == LastError::NoAnswer);
  TEST_ASSERT_TRUE(classify_error(1, 0, false, TransportDetail{}) == LastError::Transport);
  TEST_ASSERT_TRUE(classify_error(1, 0, true, dns) == LastError::Tls);
  TransportDetail both;
  both.dns = true;
  both.timeout = true;
  TEST_ASSERT_TRUE(classify_error(1, 0, false, both) == LastError::Dns);
  TEST_ASSERT_TRUE(classify_error(2, 4, false, refused) == LastError::Auth); // not a transport error
  TEST_ASSERT_EQUAL_STRING("dns", last_error_name(LastError::Dns));
  TEST_ASSERT_EQUAL_STRING("port_refused", last_error_name(LastError::PortRefused));
  TEST_ASSERT_EQUAL_STRING("no_answer", last_error_name(LastError::NoAnswer));
}

// --- Rejections that age out (M03) ---

// An event counts while younger than the window; without a window always; never without an event.
void test_event_recent()
{
  TEST_ASSERT_FALSE(event_recent(0, 0, 600));
  TEST_ASSERT_TRUE(event_recent(12, 599, 600));
  TEST_ASSERT_FALSE(event_recent(12, 600, 600));
  TEST_ASSERT_TRUE(event_recent(1, 100000, 0));
}

// The level drops back to ok once the last rejection and refusal are older than the window; flapping warns.
void test_health_recent_and_flapping()
{
  HealthInput in;
  in.enabled = true;
  in.settings_valid = true;
  in.connected = true;
  in.recent_s = 600;
  in.decode_errors = 12;
  in.decode_error_age_s = 10;
  TEST_ASSERT_TRUE(health_level(in) == Level::Warn);
  in.decode_error_age_s = 600;
  TEST_ASSERT_TRUE(health_level(in) == Level::Ok);
  in.publish_failed = 3;
  in.publish_failed_age_s = 599;
  TEST_ASSERT_TRUE(health_level(in) == Level::Warn);
  in.publish_failed_age_s = 601;
  TEST_ASSERT_TRUE(health_level(in) == Level::Ok);
  in.flapping = true;
  TEST_ASSERT_TRUE(health_level(in) == Level::Warn);
}

// --- Payload (M06) ---

// A bare payload may end with a line end or spaces; leading white space and an empty rest are refused.
void test_payload_trailing_white_space()
{
  double v = 0;
  TEST_ASSERT_TRUE(bare_number("33\n", v) == DecodeError::Ok);
  TEST_ASSERT_EQUAL_FLOAT(33.0, v);
  TEST_ASSERT_TRUE(bare_number("33\r\n", v) == DecodeError::Ok);
  TEST_ASSERT_TRUE(bare_number("21.5 \t", v) == DecodeError::Ok);
  TEST_ASSERT_EQUAL_FLOAT(21.5, v);
  TEST_ASSERT_TRUE(bare_number(" 33", v) == DecodeError::NotNumber);
  TEST_ASSERT_TRUE(bare_number("\r\n", v) == DecodeError::Empty);
  TEST_ASSERT_TRUE(bare_number("33\n5", v) == DecodeError::NotNumber);
  Decoded d;
  TEST_ASSERT_TRUE(decode_payload("1\n", 2, "", Target::Binary, Range{}, 256, nullptr, d) == DecodeError::Ok);
  TEST_ASSERT_TRUE(d.binary);
}

// Hexadecimal numbers are not decimal numbers: refused bare and in a JSON text; infinity and NaN too.
void test_payload_hex_refused()
{
  double v = 0;
  TEST_ASSERT_TRUE(bare_number("0x10", v) == DecodeError::NotNumber);
  TEST_ASSERT_TRUE(bare_number("-0X1p3", v) == DecodeError::NotNumber);
  TEST_ASSERT_TRUE(bare_number("+0x1", v) == DecodeError::NotNumber);
  TEST_ASSERT_TRUE(bare_number("inf", v) == DecodeError::NotNumber);
  TEST_ASSERT_TRUE(bare_number("nan", v) == DecodeError::NotNumber);
  TEST_ASSERT_TRUE(bare_number("0", v) == DecodeError::Ok);
  TEST_ASSERT_TRUE(bare_number("1e1", v) == DecodeError::Ok);
  TEST_ASSERT_EQUAL_FLOAT(10.0, v);
  Decoded d;
  const char *json = "{\"v\":\"0x10\"}";
  TEST_ASSERT_TRUE(decode_payload(json, std::strlen(json), "v", Target::Number, Range{0, 100}, 256, nullptr, d) ==
                   DecodeError::NotNumber);
}

// --- Message copy ---

// A message that fits is copied whole; NUL and invalid UTF-8 bytes become '?'.
void test_copy_message_whole_and_sanitised()
{
  char out[32];
  MessageCopy c = copy_message("{\"t\":1}", 7, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("{\"t\":1}", out);
  TEST_ASSERT_EQUAL_UINT16(7, c.len);
  TEST_ASSERT_FALSE(c.truncated);
  const char raw[] = {'a', '\0', 'b', static_cast<char>(0xFF), static_cast<char>(0xC3), 'c'};
  c = copy_message(raw, sizeof raw, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("a?b??c", out);
  TEST_ASSERT_FALSE(c.truncated);
  const char surrogate[] = {static_cast<char>(0xED), static_cast<char>(0xA0), static_cast<char>(0x80)};
  c = copy_message(surrogate, sizeof surrogate, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("???", out);
  const char overlong[] = {static_cast<char>(0xC0), static_cast<char>(0xAF)};
  c = copy_message(overlong, sizeof overlong, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("??", out);
}

// A cut never splits a character: "żółw" (8 bytes) in 6 bytes with the NUL keeps "żó" (4 bytes).
void test_copy_message_cut_at_character()
{
  char out[6];
  const char *text = "żółw";
  MessageCopy c = copy_message(text, std::strlen(text), out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("żó", out);
  TEST_ASSERT_EQUAL_UINT16(4, c.len);
  TEST_ASSERT_TRUE(c.truncated);
  char exact[9];
  c = copy_message(text, std::strlen(text), exact, sizeof exact); // 8 bytes + NUL: fits exactly
  TEST_ASSERT_EQUAL_STRING("żółw", exact);
  TEST_ASSERT_FALSE(c.truncated);
  char one[1];
  c = copy_message("abc", 3, one, sizeof one);
  TEST_ASSERT_EQUAL_STRING("", one);
  TEST_ASSERT_TRUE(c.truncated);
}

// --- JSON field paths ---

// A zigbee2mqtt-like message: values by their dot paths in document order; arrays and names with '.' skipped.
void test_key_paths_of_object()
{
  const char *msg = "{\"temperature\":21.7,\"battery\":{\"level\":98,\"low\":false},\"list\":[1,2],"
                    "\"a.b\":1,\"\":2,\"name\":\"kuchnia\",\"none\":null}";
  KeyPaths k;
  TEST_ASSERT_TRUE(json_key_paths(msg, std::strlen(msg), 32, nullptr, k));
  TEST_ASSERT_EQUAL_UINT8(5, k.count);
  TEST_ASSERT_EQUAL_STRING("temperature", k.path[0]);
  TEST_ASSERT_EQUAL_STRING("battery.level", k.path[1]);
  TEST_ASSERT_EQUAL_STRING("battery.low", k.path[2]);
  TEST_ASSERT_EQUAL_STRING("name", k.path[3]);
  TEST_ASSERT_EQUAL_STRING("none", k.path[4]);
  TEST_ASSERT_FALSE(k.more);
}

// Not an object: false and an empty list (a bare number, an array, broken JSON, nothing).
void test_key_paths_not_object()
{
  KeyPaths k;
  TEST_ASSERT_FALSE(json_key_paths("21.5", 4, 32, nullptr, k));
  TEST_ASSERT_FALSE(json_key_paths("[1]", 3, 32, nullptr, k));
  TEST_ASSERT_FALSE(json_key_paths("{\"a\":", 5, 32, nullptr, k));
  TEST_ASSERT_FALSE(json_key_paths("", 0, 32, nullptr, k));
  TEST_ASSERT_EQUAL_UINT8(0, k.count);
}

// A path longer than the field limit is left out (more); at exactly the limit it stays.
void test_key_paths_field_limit()
{
  const char *msg = "{\"abcd\":{\"efg\":1},\"abcd2\":{\"efghi\":2}}"; // "abcd.efg" 8, "abcd2.efghi" 11
  KeyPaths k;
  TEST_ASSERT_TRUE(json_key_paths(msg, std::strlen(msg), 8, nullptr, k));
  TEST_ASSERT_EQUAL_UINT8(1, k.count);
  TEST_ASSERT_EQUAL_STRING("abcd.efg", k.path[0]);
  TEST_ASSERT_TRUE(k.more);
  TEST_ASSERT_TRUE(json_key_paths(msg, std::strlen(msg), 11, nullptr, k));
  TEST_ASSERT_EQUAL_UINT8(2, k.count);
  TEST_ASSERT_FALSE(k.more);
}

// More than kKeyPathsMax values: the first kKeyPathsMax and more.
void test_key_paths_count_limit()
{
  char msg[400] = "{";
  for (std::size_t i = 0; i < kKeyPathsMax + 1; ++i)
  {
    char item[16];
    std::snprintf(item, sizeof item, "%s\"k%u\":%u", i > 0 ? "," : "", static_cast<unsigned>(i),
                  static_cast<unsigned>(i));
    std::strcat(msg, item);
  }
  std::strcat(msg, "}");
  KeyPaths k;
  TEST_ASSERT_TRUE(json_key_paths(msg, std::strlen(msg), 32, nullptr, k));
  TEST_ASSERT_EQUAL_UINT8(kKeyPathsMax, k.count);
  TEST_ASSERT_EQUAL_STRING("k15", k.path[kKeyPathsMax - 1]);
  TEST_ASSERT_TRUE(k.more);
}

// --- Missing field text ---

// The whole text with the alternatives, and without any.
void test_field_missing_text_exact()
{
  KeyPaths k;
  k.count = 3;
  std::strcpy(k.path[0], "a");
  std::strcpy(k.path[1], "b");
  std::strcpy(k.path[2], "c");
  char out[160];
  std::size_t n = field_missing_text("x", k, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("W ostatniej wiadomości nie ma pola „x” – dostępne: a, b, c", out);
  TEST_ASSERT_EQUAL_UINT32(std::strlen(out), n);
  KeyPaths none;
  field_missing_text("temp", none, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("W ostatniej wiadomości nie ma pola „temp” – "
                           "wiadomość nie ma pól z wartością",
                           out);
  k.more = true;
  field_missing_text("x", k, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("W ostatniej wiadomości nie ma pola „x” – dostępne: a, b, c, …", out);
}

// A list that does not fit ends with ", …" after the last whole name; a buffer without room for the head gives "".
void test_field_missing_text_cut()
{
  KeyPaths k;
  k.count = 3;
  std::strcpy(k.path[0], "alpha");
  std::strcpy(k.path[1], "beta");
  std::strcpy(k.path[2], "gamma");
  const char *head = "W ostatniej wiadomości nie ma pola „x” – dostępne: ";
  const std::size_t h = std::strlen(head);
  char out[160];
  // Room for "alpha, beta" + ", …" but not for ", gamma": h + 11 + 5 + NUL.
  field_missing_text("x", k, out, h + 11 + 5 + 1);
  TEST_ASSERT_EQUAL_STRING("W ostatniej wiadomości nie ma pola „x” – dostępne: alpha, beta, …", out);
  // Exactly the whole list: h + 18 + NUL.
  field_missing_text("x", k, out, h + 18 + 1);
  TEST_ASSERT_EQUAL_STRING("W ostatniej wiadomości nie ma pola „x” – dostępne: alpha, beta, gamma", out);
  // Room for the ellipsis only.
  field_missing_text("x", k, out, h + 5 + 1);
  TEST_ASSERT_EQUAL_STRING("W ostatniej wiadomości nie ma pola „x” – dostępne: …", out);
  TEST_ASSERT_EQUAL_UINT32(0, field_missing_text("x", k, out, h));
  TEST_ASSERT_EQUAL_STRING("", out);
}

// --- Listen filter ---

// Wildcards as whole levels, '#' last, a name as the first level.
void test_listen_filter_check()
{
  TEST_ASSERT_TRUE(listen_filter_check("zigbee2mqtt/+", 96) == FilterError::Ok);
  TEST_ASSERT_TRUE(listen_filter_check("zigbee2mqtt/#", 96) == FilterError::Ok);
  TEST_ASSERT_TRUE(listen_filter_check("home/+/temp", 96) == FilterError::Ok);
  TEST_ASSERT_TRUE(listen_filter_check("home/kitchen/temp", 96) == FilterError::Ok);
  TEST_ASSERT_TRUE(listen_filter_check("", 96) == FilterError::Empty);
  TEST_ASSERT_TRUE(listen_filter_check("#", 96) == FilterError::NoRoot);
  TEST_ASSERT_TRUE(listen_filter_check("+/temp", 96) == FilterError::NoRoot);
  TEST_ASSERT_TRUE(listen_filter_check("/temp", 96) == FilterError::NoRoot);
  TEST_ASSERT_TRUE(listen_filter_check("home/#/temp", 96) == FilterError::BadWildcard);
  TEST_ASSERT_TRUE(listen_filter_check("home/a+", 96) == FilterError::BadWildcard);
  TEST_ASSERT_TRUE(listen_filter_check("home/#x", 96) == FilterError::BadWildcard);
  TEST_ASSERT_TRUE(listen_filter_check("abcd", 4) == FilterError::Ok);
  TEST_ASSERT_TRUE(listen_filter_check("abcde", 4) == FilterError::TooLong);
  TEST_ASSERT_EQUAL_STRING("no_root", filter_error_name(FilterError::NoRoot));
  TEST_ASSERT_EQUAL_STRING("bad_wildcard", filter_error_name(FilterError::BadWildcard));
}

// MQTT matching: '+' one level (also an empty one), '#' the rest and the parent.
void test_topic_matches()
{
  TEST_ASSERT_TRUE(topic_matches("a/+", "a/b"));
  TEST_ASSERT_TRUE(topic_matches("a/+", "a/"));
  TEST_ASSERT_FALSE(topic_matches("a/+", "a/b/c"));
  TEST_ASSERT_FALSE(topic_matches("a/+", "a"));
  TEST_ASSERT_TRUE(topic_matches("a/#", "a"));
  TEST_ASSERT_TRUE(topic_matches("a/#", "a/b/c"));
  TEST_ASSERT_FALSE(topic_matches("a/#", "ab/c"));
  TEST_ASSERT_TRUE(topic_matches("a/+/c", "a/x/c"));
  TEST_ASSERT_FALSE(topic_matches("a/+/c", "a/x/d"));
  TEST_ASSERT_FALSE(topic_matches("a/+/#", "a"));
  TEST_ASSERT_TRUE(topic_matches("a/+/#", "a/x"));
  TEST_ASSERT_TRUE(topic_matches("a/b", "a/b"));
  TEST_ASSERT_FALSE(topic_matches("a/b", "a/bc"));
  TEST_ASSERT_FALSE(topic_matches("a/b", "a/b/"));
}

// --- Listen store ---

// New topics in order, an update replaces the payload, a full store counts the drop, a long payload is cut.
void test_listen_store()
{
  ListenEntry entries[2];
  char pool[2 * (8 + 1)];
  ListenStore s;
  listen_store_init(s, entries, 2, pool, 8);
  TEST_ASSERT_TRUE(listen_put(s, "a/1", "{\"t\":1}", 7, 100) == ListenPut::Added);
  TEST_ASSERT_TRUE(listen_put(s, "a/2", "0123456789", 10, 200) == ListenPut::Added);
  TEST_ASSERT_TRUE(listen_put(s, "a/1", "{\"t\":2}", 7, 300) == ListenPut::Updated);
  TEST_ASSERT_TRUE(listen_put(s, "a/3", "x", 1, 400) == ListenPut::Full);
  TEST_ASSERT_EQUAL_UINT8(2, s.count);
  TEST_ASSERT_EQUAL_UINT32(1, s.dropped);
  TEST_ASSERT_EQUAL_STRING("a/1", s.entries[0].topic);
  TEST_ASSERT_EQUAL_STRING("{\"t\":2}", s.entries[0].payload);
  TEST_ASSERT_EQUAL_UINT32(2, s.entries[0].count);
  TEST_ASSERT_EQUAL_UINT32(300, s.entries[0].at_ms);
  TEST_ASSERT_EQUAL_STRING("01234567", s.entries[1].payload);
  TEST_ASSERT_TRUE(s.entries[1].truncated);
  TEST_ASSERT_EQUAL_UINT16(8, s.entries[1].len);
}

// A topic longer than an entry holds is dropped; a fresh init empties the store.
void test_listen_store_long_topic_and_reset()
{
  ListenEntry entries[1];
  char pool[1 * (4 + 1)];
  ListenStore s;
  listen_store_init(s, entries, 1, pool, 4);
  char topic[kTopicCap + 2];
  std::memset(topic, 'a', kTopicCap + 1);
  topic[kTopicCap + 1] = '\0';
  TEST_ASSERT_TRUE(listen_put(s, topic, "1", 1, 0) == ListenPut::TooLong);
  topic[kTopicCap] = '\0'; // exactly kTopicCap: fits
  TEST_ASSERT_TRUE(listen_put(s, topic, "1", 1, 0) == ListenPut::Added);
  TEST_ASSERT_EQUAL_UINT32(1, s.dropped);
  listen_store_init(s, entries, 1, pool, 4);
  TEST_ASSERT_EQUAL_UINT8(0, s.count);
  TEST_ASSERT_EQUAL_UINT32(0, s.dropped);
  TEST_ASSERT_EQUAL_STRING("", s.entries[0].payload);
}

// --- Listen decisions ---

// Duration bounds, the shared subscription and the remaining time.
void test_listen_decisions()
{
  TEST_ASSERT_FALSE(listen_duration_ok(59, 60, 300));
  TEST_ASSERT_TRUE(listen_duration_ok(60, 60, 300));
  TEST_ASSERT_TRUE(listen_duration_ok(300, 60, 300));
  TEST_ASSERT_FALSE(listen_duration_ok(301, 60, 300));
  const char *subs[] = {"", "home/temp", nullptr};
  TEST_ASSERT_FALSE(listen_needs_subscription("home/temp", subs, 3));
  TEST_ASSERT_TRUE(listen_needs_subscription("home/#", subs, 3));
  TEST_ASSERT_TRUE(listen_needs_subscription("home/temp", subs, 0));
  TEST_ASSERT_EQUAL_UINT32(60, listen_remaining_s(1000, 60000, 1000));
  TEST_ASSERT_EQUAL_UINT32(1, listen_remaining_s(1000, 60000, 60999));
  TEST_ASSERT_EQUAL_UINT32(0, listen_remaining_s(1000, 60000, 61000));
  TEST_ASSERT_EQUAL_UINT32(60, listen_remaining_s(0xFFFFFF00u, 60000, 0xFFFFFF00u)); // across the wrap
}

// Runs the tests.
// unsubscribe_needed: shared by another channel, only self, shared with the listen filter, empty topic.
void test_unsubscribe_needed()
{
  const char *subs[3] = {"home/a", "home/b", "home/a"};
  TEST_ASSERT_FALSE(mqtt_model::unsubscribe_needed("home/a", subs, 3, 0, nullptr));
  TEST_ASSERT_TRUE(mqtt_model::unsubscribe_needed("home/b", subs, 3, 1, nullptr));
  TEST_ASSERT_FALSE(mqtt_model::unsubscribe_needed("home/b", subs, 3, 1, "home/b"));
  TEST_ASSERT_TRUE(mqtt_model::unsubscribe_needed("home/b", subs, 3, 1, "home/#"));
  TEST_ASSERT_FALSE(mqtt_model::unsubscribe_needed("", subs, 3, 1, nullptr));
}

// Runs the subscribe budget over `pending` channels of one call each, 4 calls per pass, recording the order the
// channels are served in; returns the passes needed.
uint8_t subscribe_passes(uint8_t pending, uint8_t *order)
{
  uint8_t next = 0;
  uint8_t passes = 0;
  while (next < pending)
  {
    uint8_t sent = 0;
    while (next < pending && mqtt_model::subscribe_call_allowed(sent, 4))
    {
      order[next] = next;
      ++next;
      ++sent;
    }
    ++passes;
  }
  return passes;
}

// Subscribe budget: 0 pending channels need no pass, 4 one pass, 9 three passes; the list order is kept; the
// boundary of the budget itself (3 and 4 calls sent).
void test_subscribe_budget()
{
  uint8_t order[9] = {};
  TEST_ASSERT_EQUAL_UINT8(0, subscribe_passes(0, order));
  TEST_ASSERT_EQUAL_UINT8(1, subscribe_passes(4, order));
  TEST_ASSERT_EQUAL_UINT8(3, subscribe_passes(9, order));
  for (uint8_t i = 0; i < 9; ++i)
  {
    TEST_ASSERT_EQUAL_UINT8(i, order[i]);
  }
  TEST_ASSERT_TRUE(mqtt_model::subscribe_call_allowed(3, 4));
  TEST_ASSERT_FALSE(mqtt_model::subscribe_call_allowed(4, 4));
  TEST_ASSERT_FALSE(mqtt_model::subscribe_call_allowed(5, 4));
  TEST_ASSERT_FALSE(mqtt_model::subscribe_call_allowed(0, 0));
}

// Test runner.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_latency_before_outbox_model);
  RUN_TEST(test_latency_after_send_budget);
  RUN_TEST(test_send_budget_time_limit);
  RUN_TEST(test_send_budget_count_and_wrap);
  RUN_TEST(test_rate_per_minute);
  RUN_TEST(test_flap_meter);
  RUN_TEST(test_flap_meter_ring);
  RUN_TEST(test_classify_transport_detail);
  RUN_TEST(test_event_recent);
  RUN_TEST(test_health_recent_and_flapping);
  RUN_TEST(test_payload_trailing_white_space);
  RUN_TEST(test_payload_hex_refused);
  RUN_TEST(test_copy_message_whole_and_sanitised);
  RUN_TEST(test_copy_message_cut_at_character);
  RUN_TEST(test_key_paths_of_object);
  RUN_TEST(test_key_paths_not_object);
  RUN_TEST(test_key_paths_field_limit);
  RUN_TEST(test_key_paths_count_limit);
  RUN_TEST(test_field_missing_text_exact);
  RUN_TEST(test_field_missing_text_cut);
  RUN_TEST(test_listen_filter_check);
  RUN_TEST(test_topic_matches);
  RUN_TEST(test_listen_store);
  RUN_TEST(test_listen_store_long_topic_and_reset);
  RUN_TEST(test_listen_decisions);
  RUN_TEST(test_unsubscribe_needed);
  RUN_TEST(test_subscribe_budget);
  return UNITY_END();
}
