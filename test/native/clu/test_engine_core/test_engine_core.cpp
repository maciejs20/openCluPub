// Purpose: native tests of lib/clu/clu_engine_core, the Lua-free core of both engines: the head-and-tail fit of error
// texts (message_fit), the object timer, the text builder growth, the event ring, the client table and the
// ReadableResult formatter (F-32) with the same cases as test_readable_result (Lua engine) and the shared req: vectors
// (test/native/support/req_vectors.txt) whose answer is one value.  No Lua state is used anywhere in this suite.
// Run: bash .claude/skills/openclu-coding/test.sh test_engine_core

#include "client_table.h"
#include "event_ring.h"
#include "message_fit.h"
#include "object_timer.h"
#include "readable_value.h"
#include "text_builder.h"

#include "lua_lexer.h"
#include "../../support/req_vectors.h"

#include <unity.h>

#include "clu_version.h"

#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using grenton::runtime::fit_message;
using namespace grenton::runtime;

// Unity hooks (nothing to set up).
void setUp() {}
void tearDown() {}

namespace
{

// Counting allocator with the BlockAlloc (lua_Alloc) contract: live blocks counted, `fail` refuses every allocation.
struct Heap
{
  int live = 0;
  bool fail = false;
};

// BlockAlloc over malloc/realloc/free of `ud` (a Heap).
void *heap_alloc(void *ud, void *ptr, std::size_t, std::size_t size)
{
  Heap *heap = static_cast<Heap *>(ud);
  if (size == 0)
  {
    if (ptr != nullptr)
    {
      std::free(ptr);
      heap->live -= 1;
    }
    return nullptr;
  }
  if (heap->fail)
  {
    return nullptr;
  }
  void *next = std::realloc(ptr, size);
  if (next != nullptr && ptr == nullptr)
  {
    heap->live += 1;
  }
  return next;
}

// ---- message fit

// A text that fits is copied whole, also one exactly as long as the room.
void test_text_that_fits_is_copied()
{
  char out[8];
  TEST_ASSERT_EQUAL_UINT32(3, fit_message(out, sizeof out, "abc"));
  TEST_ASSERT_EQUAL_STRING("abc", out);
  TEST_ASSERT_EQUAL_UINT32(7, fit_message(out, sizeof out, "abcdefg"));
  TEST_ASSERT_EQUAL_STRING("abcdefg", out);
}

// No buffer, no room and no text.
void test_empty_cases()
{
  char out[4] = "xyz";
  TEST_ASSERT_EQUAL_UINT32(0, fit_message(out, 0, "abc"));
  TEST_ASSERT_EQUAL_STRING("xyz", out);
  TEST_ASSERT_EQUAL_UINT32(0, fit_message(nullptr, 4, "abc"));
  TEST_ASSERT_EQUAL_UINT32(0, fit_message(out, sizeof out, nullptr));
  TEST_ASSERT_EQUAL_STRING("", out);
}

// One byte over the room: start, joint and end (end two thirds of the room after the joint).
void test_one_byte_over_keeps_start_and_end()
{
  char out[16];
  TEST_ASSERT_EQUAL_UINT32(15, fit_message(out, sizeof out, "0123456789ABCDEF"));
  TEST_ASSERT_EQUAL_STRING("0123 \xE2\x80\xA6 ABCDEF", out);
  TEST_ASSERT_EQUAL_UINT32(15, fit_message(out, sizeof out, "0123456789ABCDEFGHIJ"));
  TEST_ASSERT_EQUAL_STRING("0123 \xE2\x80\xA6 EFGHIJ", out);
}

// Room below the joint and one byte on each side: only the start is kept.
void test_small_room_keeps_start()
{
  char out[7];
  TEST_ASSERT_EQUAL_UINT32(6, fit_message(out, sizeof out, "0123456789"));
  TEST_ASSERT_EQUAL_STRING("012345", out);
  char out8[8];
  TEST_ASSERT_EQUAL_UINT32(7, fit_message(out8, sizeof out8, "0123456789"));
  TEST_ASSERT_EQUAL_STRING("0 \xE2\x80\xA6 9", out8);
}

// Cuts fall on UTF-8 character boundaries (Polish letters are two bytes).
void test_cuts_on_character_boundaries()
{
  char out[16];
  // "a" + ten times "ą": the start cut lands inside a letter and moves back, the end one starts on a letter.
  TEST_ASSERT_EQUAL_UINT32(14, fit_message(out, sizeof out, "a\xC4\x85\xC4\x85\xC4\x85\xC4\x85\xC4\x85\xC4\x85\xC4\x85"
                                                              "\xC4\x85\xC4\x85\xC4\x85"));
  TEST_ASSERT_EQUAL_STRING("a\xC4\x85 \xE2\x80\xA6 \xC4\x85\xC4\x85\xC4\x85", out);
  // Ten times "ą" then "b": the end cut lands on a continuation byte and moves forward.
  TEST_ASSERT_EQUAL_UINT32(14, fit_message(out, sizeof out, "\xC4\x85\xC4\x85\xC4\x85\xC4\x85\xC4\x85\xC4\x85\xC4\x85"
                                                              "\xC4\x85\xC4\x85\xC4\x85" "b"));
  TEST_ASSERT_EQUAL_STRING("\xC4\x85\xC4\x85 \xE2\x80\xA6 \xC4\x85\xC4\x85" "b", out);
}

// The coroutine.wrap recursion message: 200 position prefixes, then the cause; the fit keeps the cause.
void test_coroutine_chain_keeps_cause()
{
  std::string msg;
  for (int i = 0; i < 200; ++i)
  {
    msg += "(req):1: ";
  }
  msg += "C stack overflow";
  char out[160];
  TEST_ASSERT_EQUAL_UINT32(159, fit_message(out, sizeof out, msg.c_str()));
  const std::string got(out);
  TEST_ASSERT_EQUAL_STRING(msg.substr(0, 52).c_str(), got.substr(0, 52).c_str());
  TEST_ASSERT_EQUAL_STRING(" \xE2\x80\xA6 ", got.substr(52, 5).c_str());
  TEST_ASSERT_EQUAL_STRING(msg.substr(msg.size() - 102).c_str(), got.substr(57).c_str());
  TEST_ASSERT_EQUAL_STRING("C stack overflow", got.substr(got.size() - 16).c_str());
}

// ---- event ring

// One ring entry of the tests.
struct Item
{
  int value = 0;
};

// FIFO order, growth by the chunk (4 here), also across a wrapped head; the block is freed by release().
void test_event_ring_fifo_and_growth()
{
  Heap heap;
  EventRing<Item, 4> ring;
  ring.configure(&heap_alloc, &heap);
  for (int i = 0; i < 3; ++i)
  {
    TEST_ASSERT_TRUE(ring.push(Item{ i }));
  }
  Item out;
  TEST_ASSERT_TRUE(ring.pop(out));
  TEST_ASSERT_EQUAL_INT(0, out.value);
  TEST_ASSERT_TRUE(ring.pop(out));
  TEST_ASSERT_EQUAL_INT(1, out.value);
  // Head at 2: entries 3..6 wrap around the 4-entry block, the fifth new one grows it to 8.
  for (int i = 3; i < 7; ++i)
  {
    TEST_ASSERT_TRUE(ring.push(Item{ i }));
  }
  TEST_ASSERT_EQUAL_INT(8, ring.capacity());
  TEST_ASSERT_EQUAL_INT(5, ring.size());
  for (int want = 2; want < 7; ++want)
  {
    TEST_ASSERT_TRUE(ring.pop(out));
    TEST_ASSERT_EQUAL_INT(want, out.value);
  }
  TEST_ASSERT_FALSE(ring.pop(out));
  TEST_ASSERT_EQUAL_INT(1, heap.live);
  ring.release();
  TEST_ASSERT_EQUAL_INT(0, heap.live);
  TEST_ASSERT_EQUAL_INT(0, ring.capacity());
}

// Without memory a full ring refuses the entry and keeps the waiting ones; without an allocator (never configured,
// or after release()) nothing is appended.
void test_event_ring_no_memory_and_no_allocator()
{
  Heap heap;
  EventRing<Item, 2> ring;
  TEST_ASSERT_FALSE(ring.push(Item{ 1 }));
  ring.configure(&heap_alloc, &heap);
  TEST_ASSERT_TRUE(ring.push(Item{ 1 }));
  TEST_ASSERT_TRUE(ring.push(Item{ 2 }));
  heap.fail = true;
  TEST_ASSERT_FALSE(ring.push(Item{ 3 }));
  TEST_ASSERT_EQUAL_INT(2, ring.size());
  Item out;
  TEST_ASSERT_TRUE(ring.pop(out));
  TEST_ASSERT_EQUAL_INT(1, out.value);
  heap.fail = false;
  ring.release();
  TEST_ASSERT_EQUAL_INT(0, heap.live);
  TEST_ASSERT_FALSE(ring.push(Item{ 4 }));
  TEST_ASSERT_EQUAL_INT(0, heap.live);
}

// ---- client table

// A UDP key.
ClientKey udp_key(const char *ip, std::uint16_t port, std::uint32_t id)
{
  ClientKey key;
  key.ip = ip;
  key.port = port;
  key.id = id;
  return key;
}

// Adds a client of `key` with `report` and list handle `list`; false without memory.
bool add_client(ClientTable &table, const ClientKey &key, const char *report, int list)
{
  Client *slot = table.prepare(key, report, std::strlen(report));
  if (slot == nullptr)
  {
    return false;
  }
  slot->list = list;
  table.commit();
  return true;
}

// Registration: life 60, the first report kept, lookup by (ip, port, id) and by UUID; remove shifts the rest down.
void test_client_table_register_find_remove()
{
  Heap heap;
  ClientTable table;
  table.configure(&heap_alloc, &heap);
  TEST_ASSERT_TRUE(add_client(table, udp_key("10.0.0.1", 4344, 7), "clientReport:7:{1}", 11));
  TEST_ASSERT_TRUE(add_client(table, udp_key("10.0.0.2", 4344, 7), "clientReport:7:{2}", 12));
  ClientKey mqtt;
  mqtt.kind = ClientKind::Mqtt;
  mqtt.session = 3;
  mqtt.uuid = "0123456789abcdef0123456789abcdef0123";
  TEST_ASSERT_TRUE(add_client(table, mqtt, "clientReport:1:}", 13));
  TEST_ASSERT_EQUAL_INT(3, table.count());
  TEST_ASSERT_EQUAL_INT(kClientLife, table.at(0).life);
  TEST_ASSERT_EQUAL_STRING("clientReport:7:{1}", table.at(0).prev);
  TEST_ASSERT_EQUAL_INT(1, table.find_udp("10.0.0.2", 4344, 7));
  TEST_ASSERT_EQUAL_INT(-1, table.find_udp("10.0.0.2", 4345, 7));
  TEST_ASSERT_EQUAL_INT(-1, table.find_udp("10.0.0.2", 4344, 8));
  TEST_ASSERT_EQUAL_INT(2, table.find_mqtt("0123456789abcdef0123456789abcdef0123"));
  TEST_ASSERT_EQUAL_INT(-1, table.find_mqtt("0123456789abcdef0123456789abcdef0124"));
  table.remove(0);
  TEST_ASSERT_EQUAL_INT(2, table.count());
  TEST_ASSERT_EQUAL_INT(12, table.at(0).list);
  TEST_ASSERT_EQUAL_INT(0, table.find_udp("10.0.0.2", 4344, 7));
  TEST_ASSERT_EQUAL_INT(1, table.find_mqtt("0123456789abcdef0123456789abcdef0123"));
  table.release();
  TEST_ASSERT_EQUAL_INT(0, heap.live);
  TEST_ASSERT_EQUAL_INT(0, table.count());
}

// A report differs by length or bytes; store() keeps the copy and grows it only for a longer one.
void test_client_table_report_copy()
{
  Heap heap;
  ClientTable table;
  table.configure(&heap_alloc, &heap);
  TEST_ASSERT_TRUE(add_client(table, udp_key("10.0.0.1", 4344, 1), "clientReport:1:{1}", 1));
  Client &c = table.at(0);
  TEST_ASSERT_FALSE(ClientTable::differs(c, "clientReport:1:{1}", 18));
  TEST_ASSERT_TRUE(ClientTable::differs(c, "clientReport:1:{2}", 18));
  TEST_ASSERT_TRUE(ClientTable::differs(c, "clientReport:1:{10}", 19));
  const std::size_t cap = c.prev_cap;
  TEST_ASSERT_TRUE(table.store(c, "clientReport:1:}", 16));
  TEST_ASSERT_EQUAL_UINT32(cap, c.prev_cap);
  TEST_ASSERT_EQUAL_STRING("clientReport:1:}", c.prev);
  TEST_ASSERT_TRUE(table.store(c, "clientReport:1:{100}", 20));
  TEST_ASSERT_EQUAL_UINT32(21u, c.prev_cap);
  heap.fail = true;
  TEST_ASSERT_FALSE(table.store(c, "clientReport:1:{1000000}", 24));
  TEST_ASSERT_EQUAL_STRING("clientReport:1:{100}", c.prev);
  // No memory for a new client: nothing is counted.
  TEST_ASSERT_EQUAL_INT(1, table.count());
  heap.fail = false;
  table.release();
  TEST_ASSERT_EQUAL_INT(0, heap.live);
}

// The table grows by 8 entries; the ninth client needs a new block, without memory it is refused.
void test_client_table_growth_without_memory()
{
  Heap heap;
  ClientTable table;
  table.configure(&heap_alloc, &heap);
  for (std::uint32_t id = 0; id < 8; ++id)
  {
    TEST_ASSERT_TRUE(add_client(table, udp_key("10.0.0.1", 4344, id), "r", 1));
  }
  heap.fail = true;
  TEST_ASSERT_FALSE(add_client(table, udp_key("10.0.0.1", 4344, 8), "r", 1));
  TEST_ASSERT_EQUAL_INT(8, table.count());
  heap.fail = false;
  TEST_ASSERT_TRUE(add_client(table, udp_key("10.0.0.1", 4344, 8), "r", 1));
  TEST_ASSERT_EQUAL_INT(8, table.find_udp("10.0.0.1", 4344, 8));
  table.release();
  TEST_ASSERT_EQUAL_INT(0, heap.live);
}

// Poll pass (Z-746): no pass without a client (the pending ticks are spent) or without ticks; a pass takes its
// ticks once and stays open with its cursor until closed; newer ticks wait for the next pass; release ends a pass.
void test_client_table_poll_pass_open_and_close()
{
  Heap heap;
  ClientTable table;
  table.configure(&heap_alloc, &heap);
  std::uint32_t due = 3;
  TEST_ASSERT_FALSE(table.open_poll(due));
  TEST_ASSERT_EQUAL_UINT32(0u, due);
  TEST_ASSERT_TRUE(add_client(table, udp_key("10.0.0.1", 4344, 1), "r", 1));
  TEST_ASSERT_FALSE(table.open_poll(due));
  due = 2;
  TEST_ASSERT_TRUE(table.open_poll(due));
  TEST_ASSERT_EQUAL_UINT32(0u, due);
  TEST_ASSERT_EQUAL_INT(2, table.poll_ticks());
  TEST_ASSERT_EQUAL_INT(0, table.poll_cursor());
  table.poll_cursor() = 1;
  due = 1;
  TEST_ASSERT_TRUE(table.open_poll(due));
  TEST_ASSERT_EQUAL_UINT32(1u, due);
  TEST_ASSERT_EQUAL_INT(2, table.poll_ticks());
  TEST_ASSERT_EQUAL_INT(1, table.poll_cursor());
  table.close_poll();
  TEST_ASSERT_TRUE(table.open_poll(due));
  TEST_ASSERT_EQUAL_INT(1, table.poll_ticks());
  TEST_ASSERT_EQUAL_INT(0, table.poll_cursor());
  table.release();
  due = 1;
  TEST_ASSERT_FALSE(table.open_poll(due));
  TEST_ASSERT_EQUAL_INT(0, heap.live);
}

// A removal before the cursor keeps the open pass on the client it would handle next; at or after it, the cursor
// stays (the next client moves into its place).
void test_client_table_remove_keeps_poll_cursor()
{
  Heap heap;
  ClientTable table;
  table.configure(&heap_alloc, &heap);
  for (std::uint32_t id = 0; id < 4; ++id)
  {
    TEST_ASSERT_TRUE(add_client(table, udp_key("10.0.0.1", 4344, id), "r", static_cast<int>(id)));
  }
  std::uint32_t due = 1;
  TEST_ASSERT_TRUE(table.open_poll(due));
  table.poll_cursor() = 2;
  table.remove(0);
  TEST_ASSERT_EQUAL_INT(1, table.poll_cursor());
  TEST_ASSERT_EQUAL_INT(2, table.at(table.poll_cursor()).list);
  table.remove(1);
  TEST_ASSERT_EQUAL_INT(1, table.poll_cursor());
  TEST_ASSERT_EQUAL_INT(3, table.at(table.poll_cursor()).list);
  table.remove(1);
  TEST_ASSERT_EQUAL_INT(1, table.poll_cursor());
  TEST_ASSERT_EQUAL_INT(1, table.count());
  table.release();
  TEST_ASSERT_EQUAL_INT(0, heap.live);
}

// CLU facts: report id 1 for MQTT, the client's id for UDP; at most a whole life of ticks per pass; the head text.
void test_client_report_id_ticks_and_head()
{
  ClientKey key = udp_key("10.0.0.1", 4344, 31640);
  TEST_ASSERT_EQUAL_UINT32(31640u, client_report_id(key));
  key.kind = ClientKind::Mqtt;
  TEST_ASSERT_EQUAL_UINT32(1u, client_report_id(key));
  TEST_ASSERT_EQUAL_INT(1, client_life_ticks(1));
  TEST_ASSERT_EQUAL_INT(59, client_life_ticks(59));
  TEST_ASSERT_EQUAL_INT(60, client_life_ticks(60));
  TEST_ASSERT_EQUAL_INT(60, client_life_ticks(61));
  TEST_ASSERT_EQUAL_INT(60, client_life_ticks(0xFFFFFFFFu));
  char head[32];
  TEST_ASSERT_EQUAL_INT(20, client_report_head(31640, head, sizeof head));
  TEST_ASSERT_EQUAL_STRING("clientReport:31640:{", head);
  TEST_ASSERT_EQUAL_INT(25, client_report_head(4294967295u, head, sizeof head));
  TEST_ASSERT_EQUAL_STRING("clientReport:4294967295:{", head);
  TEST_ASSERT_EQUAL_INT(-1, client_report_head(1, head, 5));
  TEST_ASSERT_EQUAL_STRING("", head);
}

// ---- ReadableResult formatter (the cases of test_readable_result, without Lua)

// Checks the text of `v` against `expect`.
void expect_value(const ReadableValue &v, const char *expect)
{
  char out[160] = {};
  TEST_ASSERT_EQUAL_INT(static_cast<int>(std::strlen(expect)), format_readable_value(v, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(expect, out);
}

// Integers are written as decimals without a fraction (as the Lua engine, through the double).
void test_readable_integers_stay_decimal()
{
  expect_value(readable_number(1), "1");
  expect_value(readable_number(2147483648.0), "2147483648");
  expect_value(readable_number(static_cast<double>(7 / 2)), "3");
  expect_value(readable_number(static_cast<double>(INT64_MAX)), "9223372036854775807");
  expect_value(readable_number(static_cast<double>(INT64_MIN)), "-9223372036854775808");
}

// Other numbers are written with two decimals.
void test_readable_other_numbers_use_two_decimals()
{
  expect_value(readable_number(1.5), "1.50");
  expect_value(readable_number(3.0 / 2.0), "1.50");
  expect_value(readable_number(-0.004), "-0.00");
  expect_value(readable_number(1e15 + 0.5), "1000000000000000.50");
  expect_value(readable_number(0.005), "0.01");
}

// Z-588: an integral float like an integer, saturated like __aeabi_d2lz.
void test_readable_integral_floats_like_clu()
{
  expect_value(readable_number(2.0), "2");
  expect_value(readable_number(10.0 / 2.0), "5");
  expect_value(readable_number(1e15), "1000000000000000");
  expect_value(readable_number(std::ldexp(1.0, 31)), "2147483648");
  expect_value(readable_number(-std::ldexp(1.0, 31)), "-2147483648");
  expect_value(readable_number(std::ldexp(1.0, 53)), "9007199254740992");
  expect_value(readable_number(std::ldexp(1.0, 63)), "9223372036854775807");
  expect_value(readable_number(HUGE_VAL), "9223372036854775807");
  expect_value(readable_number(-HUGE_VAL), "-9223372036854775808");
  expect_value(readable_number(-std::ldexp(1.0, 63)), "-9223372036854775808");
  expect_value(readable_number(-0.0), "0");
  expect_value(readable_number(std::ldexp(1.0, 53) + 1.0), "9007199254740992");
}

// Z-588: NaN goes through "%.2f".
void test_readable_nan_uses_two_decimals_path()
{
  const double nan = std::nan("");
  char want[16];
  std::snprintf(want, sizeof want, "%.2f", nan);
  char out[16] = {};
  TEST_ASSERT_EQUAL_INT(static_cast<int>(std::strlen(want)),
                        format_readable_value(readable_number(nan), out, sizeof out));
  TEST_ASSERT_EQUAL_STRING(want, out);
  TEST_ASSERT_TRUE(std::strstr(out, "nan") != nullptr);
}

// Z-589: a reference as "<type>: <bare lower-case hex>" (the real-CLU "table: 701eb5f0"); no type name gives "?".
void test_readable_pointer_text_like_clu()
{
  expect_value(readable_reference("table", 0x701eb5f0u), "table: 701eb5f0");
  expect_value(readable_reference("userdata", 0xabcdefu), "userdata: abcdef");
  expect_value(readable_reference("function", 0x3fc9a0u), "function: 3fc9a0");
  expect_value(readable_reference(nullptr, 0x10u), "?: 10");
}

// Booleans, nil and strings are written as words and text (a string unchanged, also with ':' and digits).
void test_readable_words_and_text()
{
  expect_value(readable_boolean(true), "true");
  expect_value(readable_boolean(false), "false");
  expect_value(readable_nil(), "nil");
  expect_value(readable_string("a:b", 3), "a:b");
  expect_value(readable_string("0d1cef01", 8), "0d1cef01");
  expect_value(readable_string(nullptr, 0), "");
  // Not NUL-terminated: only `len` bytes.
  expect_value(readable_string("abcdef", 3), "abc");
}

// A text that does not fit (with its NUL) is refused whole and leaves ""; no buffer is -1.
void test_readable_does_not_fit()
{
  char out[4] = "xyz";
  TEST_ASSERT_EQUAL_INT(-1, format_readable_value(readable_string("abcd", 4), out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL_INT(3, format_readable_value(readable_string("abc", 3), out, sizeof out));
  TEST_ASSERT_EQUAL_INT(-1, format_readable_value(readable_boolean(false), out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL_INT(-1, format_readable_value(readable_number(1234), out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL_INT(-1, format_readable_value(readable_nil(), nullptr, 4));
  TEST_ASSERT_EQUAL_INT(-1, format_readable_value(readable_nil(), out, 0));
}

// Z-721: the longest non-text texts reach exactly the computed bounds, and every one fits a 64-byte fetchValues
// piece: integral 20 (INT64_MIN), not integral 20 (the largest magnitude below 2^52 with a fraction), a reference
// with the longest type name and an all-ones pointer.
void test_readable_bounds_fit_fetch_piece()
{
  TEST_ASSERT_EQUAL_UINT32(20u, kReadableIntegralMax);
  TEST_ASSERT_EQUAL_UINT32(20u, kReadableFractionMax);
  char out[kFetchPieceCap];
  TEST_ASSERT_EQUAL_INT(20, format_readable_value(readable_number(-HUGE_VAL), out, sizeof out));
  TEST_ASSERT_EQUAL_INT(20, format_readable_value(readable_number(-(std::ldexp(1.0, 52) - 0.5)), out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("-4503599627370495.50", out);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(kReadableNonTextMax),
                        format_readable_value(readable_reference("userdata", UINTPTR_MAX), out, sizeof out));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(kReadableNonTextMax),
                        format_readable_value(readable_reference("function", UINTPTR_MAX), out, sizeof out));
  TEST_ASSERT_TRUE(kReadableNonTextMax + 1 <= kFetchPieceCap);
  // The largest finite double is integral: saturated, not 313 characters of "%.2f".
  TEST_ASSERT_EQUAL_INT(20, format_readable_value(readable_number(-DBL_MAX), out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("-9223372036854775808", out);
}

// ---- shared req: vectors whose answer is one value

// Reads one Lua literal (numeral, string, true, false, nil) with the static lexer into `v`; false for anything else.
// `text` is changed (strings are decoded in place).
bool literal_value(std::string &text, ReadableValue &v)
{
  namespace ss = grenton::static_script;
  ss::Tokens toks;
  if (ss::tokenize(text.data(), static_cast<std::uint16_t>(text.size()), toks) != ss::LexResult::Ok ||
      toks.count != 1)
  {
    return false;
  }
  const ss::Token &t = toks.tok[0];
  const std::string_view word = ss::token_text(text.data(), t);
  if (t.kind == ss::Tok::String)
  {
    v = readable_string(text.data() + t.pos, t.len);
    return true;
  }
  if (t.kind == ss::Tok::Number)
  {
    const ss::Number n = ss::parse_number(word);
    v = readable_number(n.kind == ss::NumKind::Integer ? static_cast<double>(n.integer) : n.number);
    return n.kind != ss::NumKind::Bad;
  }
  if (t.kind == ss::Tok::Name && (word == "true" || word == "false" || word == "nil"))
  {
    v = word == "nil" ? readable_nil() : readable_boolean(word == "true");
    return true;
  }
  return false;
}

// Object and index of a body "OBJ:get(n)" (blanks and one ';' allowed); false for any other body.
bool get_body(std::string body, std::string &object, int &index)
{
  namespace ss = grenton::static_script;
  ss::Tokens toks;
  if (ss::tokenize(body.data(), static_cast<std::uint16_t>(body.size()), toks) != ss::LexResult::Ok)
  {
    return false;
  }
  const char *line = body.data();
  const bool shape = (toks.count == 6 || (toks.count == 7 && toks.tok[6].ch == ';')) &&
                     toks.tok[0].kind == ss::Tok::Name && toks.tok[1].ch == ':' &&
                     ss::token_text(line, toks.tok[2]) == "get" && toks.tok[3].ch == '(' &&
                     toks.tok[4].kind == ss::Tok::Number && toks.tok[5].ch == ')';
  if (!shape)
  {
    return false;
  }
  object = std::string(ss::token_text(line, toks.tok[0]));
  index = std::atoi(std::string(ss::token_text(line, toks.tok[4])).c_str());
  return true;
}

// The answer text of one value through the core formatter into the 2048-byte answer buffer of F-32 (a text that does
// not fit is an empty answer).
std::string answer_of(const ReadableValue &v)
{
  char out[2048];
  return format_readable_value(v, out, sizeof out) >= 0 ? std::string(out) : std::string();
}

// The value a get of `object` index `index` returns in the vector state (rep, value or nil); false when the literal
// cannot be read.
bool vector_get(test_support::VectorSet &set, const std::string &object, int index, std::string &keep,
                ReadableValue &v)
{
  test_support::VecObject &o = test_support::vec_object(set, object);
  if (o.reps.count(index) != 0)
  {
    keep = o.reps[index];
    v = readable_string(keep.data(), keep.size());
    return true;
  }
  if (o.values.count(index) == 0)
  {
    v = readable_nil();
    return true;
  }
  keep = o.values[index];
  return literal_value(keep, v);
}

// Every "answer" vector whose body is one literal or one OBJ:get(n): the core formatter gives the answer both engines
// give (test_req_vectors, test_static_req): at least the 15 literal and 15 get vectors of the file today.
void test_req_vectors_single_values()
{
  test_support::VectorSet set = test_support::load_req_vectors();
  TEST_ASSERT_TRUE_MESSAGE(!set.vectors.empty(), "req_vectors.txt not found");
  int checked = 0;
  for (const test_support::Vector &vec : set.vectors)
  {
    if (vec.kind != test_support::VecKind::Answer)
    {
      continue;
    }
    std::string keep = vec.body;
    ReadableValue v;
    std::string object;
    int index = 0;
    const bool literal = literal_value(keep, v);
    if (!literal && !(get_body(vec.body, object, index) && vector_get(set, object, index, keep, v)))
    {
      continue;
    }
    const std::string where = "req_vectors.txt line " + std::to_string(vec.line);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(vec.expect.c_str(), answer_of(v).c_str(), where.c_str());
    ++checked;
  }
  TEST_ASSERT_GREATER_OR_EQUAL_INT(30, checked);
}

// ---- text builder (growth rule) and object timer, moved here with their code

// ObjectTimer: first expiry one period after start, then every period; never without start.
void test_object_timer_period()
{
  ObjectTimer t;
  TEST_ASSERT_FALSE(t.step());
  t.start(1000);
  for (int i = 0; i < 9; ++i)
  {
    TEST_ASSERT_FALSE(t.step());
  }
  TEST_ASSERT_TRUE(t.step());
  for (int i = 0; i < 9; ++i)
  {
    TEST_ASSERT_FALSE(t.step());
  }
  TEST_ASSERT_TRUE(t.step());
  t.start(50);
  TEST_ASSERT_TRUE(t.step());
}

// Z-13: the growth rule of the CLU strBuilder – first block 128 B, then half again or the need,
// never above openClu's bound; 0 when the need itself is over the bound.
void test_text_builder_grows_like_clu_str_builder()
{
  TEST_ASSERT_EQUAL_UINT32(128u, static_cast<std::uint32_t>(text_builder_grow(0, 20, 16384)));
  TEST_ASSERT_EQUAL_UINT32(128u, static_cast<std::uint32_t>(text_builder_grow(128, 128, 16384)));
  TEST_ASSERT_EQUAL_UINT32(192u, static_cast<std::uint32_t>(text_builder_grow(128, 129, 16384)));
  TEST_ASSERT_EQUAL_UINT32(1000u, static_cast<std::uint32_t>(text_builder_grow(128, 1000, 16384)));
  TEST_ASSERT_EQUAL_UINT32(16384u, static_cast<std::uint32_t>(text_builder_grow(12000, 12001, 16384)));
  TEST_ASSERT_EQUAL_UINT32(16384u, static_cast<std::uint32_t>(text_builder_grow(12000, 16384, 16384)));
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<std::uint32_t>(text_builder_grow(12000, 16385, 16384)));
}

} // namespace

// The three CLU version texts, exactly as the CLU 5.15.24 shows them.
void test_firmware_version_texts()
{
  TEST_ASSERT_EQUAL_STRING("05.15.24-2635", grenton::clu_version::kFirmware);
  TEST_ASSERT_EQUAL_STRING("5.15.24-2635", grenton::clu_version::kJsonFirmware);
  TEST_ASSERT_EQUAL_STRING("5.15.24-2635-0-g84d87dde", grenton::clu_version::kShell);
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_text_that_fits_is_copied);
  RUN_TEST(test_empty_cases);
  RUN_TEST(test_one_byte_over_keeps_start_and_end);
  RUN_TEST(test_small_room_keeps_start);
  RUN_TEST(test_cuts_on_character_boundaries);
  RUN_TEST(test_coroutine_chain_keeps_cause);
  RUN_TEST(test_object_timer_period);
  RUN_TEST(test_text_builder_grows_like_clu_str_builder);
  RUN_TEST(test_event_ring_fifo_and_growth);
  RUN_TEST(test_event_ring_no_memory_and_no_allocator);
  RUN_TEST(test_client_table_register_find_remove);
  RUN_TEST(test_client_table_report_copy);
  RUN_TEST(test_client_table_growth_without_memory);
  RUN_TEST(test_client_table_poll_pass_open_and_close);
  RUN_TEST(test_client_table_remove_keeps_poll_cursor);
  RUN_TEST(test_client_report_id_ticks_and_head);
  RUN_TEST(test_readable_integers_stay_decimal);
  RUN_TEST(test_readable_other_numbers_use_two_decimals);
  RUN_TEST(test_readable_integral_floats_like_clu);
  RUN_TEST(test_readable_nan_uses_two_decimals_path);
  RUN_TEST(test_readable_pointer_text_like_clu);
  RUN_TEST(test_readable_words_and_text);
  RUN_TEST(test_readable_does_not_fit);
  RUN_TEST(test_readable_bounds_fit_fetch_piece);
  RUN_TEST(test_req_vectors_single_values);
  RUN_TEST(test_firmware_version_texts);
  return UNITY_END();
}
