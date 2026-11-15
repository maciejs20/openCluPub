// Purpose: native tests of the per-source log limit of Lua runtime errors (lib/clu/clu_engine_core error_log_limit,
// Z-880): first error logged, the same text counted until the repeat time, a changed text after the change gap,
// unlogged counts handed out when due, a full table forgetting the oldest source, reset and the text hash.
// Run: bash .claude/skills/openclu-coding/test.sh test_error_log_limit

#include "error_log_limit.h"
#include "message_fit.h"

#include <unity.h>

#include <cstdint>
#include <cstring>

using namespace grenton::runtime;

namespace
{

constexpr std::uint32_t kGap = 1000;
constexpr std::uint32_t kRepeat = 60000;
constexpr std::size_t kCap = 3;

ErrorLogSource g_table[kCap];

// A limit over the test table with the test times.
ErrorLogLimit make_limit()
{
  return ErrorLogLimit(g_table, kCap, ErrorLogTiming{kGap, kRepeat});
}

} // namespace

// Clears the test table (each test builds its own limit over it).
void setUp()
{
  for (ErrorLogSource &e : g_table)
  {
    e = ErrorLogSource{};
  }
}

// Nothing to release.
void tearDown() {}

// The first error of a source is logged with no repeats.
void test_first_error_logged()
{
  ErrorLogLimit lim = make_limit();
  const ErrorLogLine line = lim.on_error(4, 11, 1, 100);
  TEST_ASSERT_TRUE(line.log);
  TEST_ASSERT_EQUAL_UINT32(0, line.repeats);
  TEST_ASSERT_FALSE(line.evicted);
}

// The same text before the repeat time is counted only; one below the boundary still not logged.
void test_same_text_counted_before_repeat_time()
{
  ErrorLogLimit lim = make_limit();
  lim.on_error(4, 11, 1, 0);
  TEST_ASSERT_FALSE(lim.on_error(4, 11, 1, 100).log);
  TEST_ASSERT_FALSE(lim.on_error(4, 11, 1, kRepeat - 1).log);
}

// The same text at the repeat time is logged again with the count of the unlogged ones, then counting restarts.
void test_same_text_logged_at_repeat_time_with_count()
{
  ErrorLogLimit lim = make_limit();
  lim.on_error(4, 11, 1, 0);
  lim.on_error(4, 11, 1, 100);
  lim.on_error(4, 11, 1, 200);
  const ErrorLogLine line = lim.on_error(4, 11, 1, kRepeat);
  TEST_ASSERT_TRUE(line.log);
  TEST_ASSERT_EQUAL_UINT32(2, line.repeats);
  TEST_ASSERT_FALSE(lim.on_error(4, 11, 1, kRepeat + 1).log);
}

// A changed text inside the change gap is counted; at the gap boundary it is logged with the count.
void test_changed_text_waits_for_the_gap()
{
  ErrorLogLimit lim = make_limit();
  lim.on_error(4, 11, 1, 0);
  TEST_ASSERT_FALSE(lim.on_error(4, 22, 1, kGap - 1).log);
  const ErrorLogLine line = lim.on_error(4, 22, 1, kGap);
  TEST_ASSERT_TRUE(line.log);
  TEST_ASSERT_EQUAL_UINT32(1, line.repeats);
}

// After a changed text was logged, that text is the one compared: it repeats silently until the repeat time.
void test_logged_change_becomes_the_reference()
{
  ErrorLogLimit lim = make_limit();
  lim.on_error(4, 11, 1, 0);
  lim.on_error(4, 22, 1, kGap);
  TEST_ASSERT_FALSE(lim.on_error(4, 22, 1, 2 * kGap).log);
  TEST_ASSERT_TRUE(lim.on_error(4, 11, 1, 3 * kGap).log);
}

// Two sources are limited apart.
void test_sources_are_independent()
{
  ErrorLogLimit lim = make_limit();
  TEST_ASSERT_TRUE(lim.on_error(1, 11, 1, 0).log);
  TEST_ASSERT_TRUE(lim.on_error(2, 11, 1, 10).log);
  TEST_ASSERT_FALSE(lim.on_error(1, 11, 1, 20).log);
  TEST_ASSERT_FALSE(lim.on_error(2, 11, 1, 30).log);
}

// Several merged errors: the first is logged, the others are its repeats; a count of 0 counts as one.
void test_count_merges_repeats()
{
  ErrorLogLimit lim = make_limit();
  ErrorLogLine line = lim.on_error(1, 11, 5, 0);
  TEST_ASSERT_TRUE(line.log);
  TEST_ASSERT_EQUAL_UINT32(4, line.repeats);
  lim.on_error(1, 11, 0, 10);
  line = lim.on_error(1, 11, 3, kRepeat);
  TEST_ASSERT_EQUAL_UINT32(3, line.repeats);
}

// Unlogged errors of a silent source come out at the repeat time, once; nothing before; nothing without a count.
void test_take_due_reports_count_once()
{
  ErrorLogLimit lim = make_limit();
  std::int32_t source = -9;
  std::uint32_t repeats = 0;
  lim.on_error(7, 11, 1, 0);
  TEST_ASSERT_FALSE(lim.take_due(kRepeat, source, repeats));
  lim.on_error(7, 11, 1, 50);
  lim.on_error(7, 11, 1, 60);
  TEST_ASSERT_FALSE(lim.take_due(kRepeat - 1, source, repeats));
  TEST_ASSERT_TRUE(lim.take_due(kRepeat, source, repeats));
  TEST_ASSERT_EQUAL_INT32(7, source);
  TEST_ASSERT_EQUAL_UINT32(2, repeats);
  TEST_ASSERT_FALSE(lim.take_due(2 * kRepeat, source, repeats));
}

// The count line restarts the source's time: the same text right after it is counted, not logged.
void test_take_due_restarts_the_time()
{
  ErrorLogLimit lim = make_limit();
  std::int32_t source = 0;
  std::uint32_t repeats = 0;
  lim.on_error(7, 11, 1, 0);
  lim.on_error(7, 11, 1, 10);
  TEST_ASSERT_TRUE(lim.take_due(kRepeat, source, repeats));
  TEST_ASSERT_FALSE(lim.on_error(7, 11, 1, kRepeat + 1).log);
  TEST_ASSERT_TRUE(lim.on_error(7, 11, 1, 2 * kRepeat).log);
}

// A full table forgets the source seen longest ago and reports its unlogged count.
void test_full_table_evicts_oldest_with_count()
{
  ErrorLogLimit lim = make_limit();
  lim.on_error(1, 11, 1, 0);
  lim.on_error(2, 11, 1, 10);
  lim.on_error(3, 11, 1, 20);
  lim.on_error(1, 11, 1, 30);
  lim.on_error(2, 11, 1, 40);
  lim.on_error(2, 11, 1, 45);
  const ErrorLogLine line = lim.on_error(4, 11, 1, 50);
  TEST_ASSERT_TRUE(line.log);
  TEST_ASSERT_FALSE(line.evicted); // source 3 (oldest) had nothing unlogged
  const ErrorLogLine next = lim.on_error(5, 11, 1, 60);
  TEST_ASSERT_TRUE(next.evicted); // source 1 (last error at 30) had one unlogged
  TEST_ASSERT_EQUAL_INT32(1, next.evicted_source);
  TEST_ASSERT_EQUAL_UINT32(1, next.evicted_repeats);
  TEST_ASSERT_FALSE(lim.on_error(2, 11, 1, 70).log); // source 2 kept
}

// reset() forgets every source: the next error is logged as a first one.
void test_reset_forgets_sources()
{
  ErrorLogLimit lim = make_limit();
  lim.on_error(1, 11, 1, 0);
  lim.on_error(1, 11, 1, 10);
  lim.reset();
  std::int32_t source = 0;
  std::uint32_t repeats = 0;
  TEST_ASSERT_FALSE(lim.take_due(kRepeat, source, repeats));
  const ErrorLogLine line = lim.on_error(1, 11, 1, 20);
  TEST_ASSERT_TRUE(line.log);
  TEST_ASSERT_EQUAL_UINT32(0, line.repeats);
}

// Without a table every error is logged and nothing is due.
void test_no_table_logs_every_error()
{
  ErrorLogLimit lim(nullptr, 4, ErrorLogTiming{kGap, kRepeat});
  TEST_ASSERT_TRUE(lim.on_error(1, 11, 1, 0).log);
  const ErrorLogLine line = lim.on_error(1, 11, 2, 1);
  TEST_ASSERT_TRUE(line.log);
  TEST_ASSERT_EQUAL_UINT32(1, line.repeats);
  std::int32_t source = 0;
  std::uint32_t repeats = 0;
  TEST_ASSERT_FALSE(lim.take_due(kRepeat, source, repeats));
}

// Times across the 32-bit wrap of the millisecond clock.
void test_times_wrap()
{
  ErrorLogLimit lim = make_limit();
  const std::uint32_t start = UINT32_MAX - 100;
  lim.on_error(1, 11, 1, start);
  TEST_ASSERT_FALSE(lim.on_error(1, 11, 1, start + kRepeat - 1).log);
  TEST_ASSERT_TRUE(lim.on_error(1, 11, 1, start + kRepeat).log);
}

// The unlogged count saturates instead of wrapping.
void test_count_saturates()
{
  ErrorLogLimit lim = make_limit();
  lim.on_error(1, 11, 1, 0);
  lim.on_error(1, 11, UINT32_MAX, 1);
  lim.on_error(1, 11, 5, 2);
  const ErrorLogLine line = lim.on_error(1, 11, 2, kRepeat);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, line.repeats);
}

// FNV-1a: known value of "a", nullptr like "", different texts differ.
void test_text_hash()
{
  TEST_ASSERT_EQUAL_HEX32(0xe40c292cu, error_text_hash("a"));
  TEST_ASSERT_EQUAL_HEX32(error_text_hash(""), error_text_hash(nullptr));
  TEST_ASSERT_EQUAL_HEX32(2166136261u, error_text_hash(""));
  TEST_ASSERT_NOT_EQUAL(error_text_hash("user.lua:3: x"), error_text_hash("user.lua:4: x"));
}

// The logged line: whole text without repeats, the count in the head with repeats.
void test_format_error_line()
{
  char out[200];
  TEST_ASSERT_EQUAL_size_t(69, format_error_line(out, sizeof out, "DIN1269", "start", 0,
                                                 "user.lua:3: attempt to call a nil value"));
  TEST_ASSERT_EQUAL_STRING("lua error in DIN1269 (start): user.lua:3: attempt to call a nil value", out);
  format_error_line(out, sizeof out, "CLU", "resume", 14, "boom");
  TEST_ASSERT_EQUAL_STRING("lua error in CLU (resume, 14 more not logged): boom", out);
  format_error_line(out, sizeof out, nullptr, nullptr, 0, nullptr);
  TEST_ASSERT_EQUAL_STRING("lua error in  (): ", out);
}

// A long text keeps its start and its end (the cause) inside the room the head leaves.
void test_format_error_line_fits_long_text()
{
  char text[300];
  for (std::size_t i = 0; i < sizeof text - 1; ++i)
  {
    text[i] = 'a';
  }
  text[sizeof text - 1] = '\0';
  text[sizeof text - 2] = 'Z';
  char out[60];
  const std::size_t n = format_error_line(out, sizeof out, "X", "start", 0, text);
  TEST_ASSERT_EQUAL_size_t(sizeof out - 1, n);
  TEST_ASSERT_EQUAL_size_t(n, std::strlen(out));
  TEST_ASSERT_EQUAL_INT(0, std::strncmp(out, "lua error in X (start): aaaa", 28));
  TEST_ASSERT_EQUAL_CHAR('Z', out[n - 1]);
  TEST_ASSERT_NOT_NULL(std::strstr(out, kFitJoint));
}

// A buffer smaller than the head: the head is cut, nothing of the text; cap 0 writes nothing.
void test_format_error_line_tiny_buffer()
{
  char out[10] = "unchanged";
  TEST_ASSERT_EQUAL_size_t(0, format_error_line(out, 0, "X", "start", 0, "t"));
  TEST_ASSERT_EQUAL_STRING("unchanged", out);
  TEST_ASSERT_EQUAL_size_t(9, format_error_line(out, sizeof out, "X", "start", 0, "t"));
  TEST_ASSERT_EQUAL_STRING("lua error", out);
}

// The count line of errors not logged.
void test_format_error_count_line()
{
  char out[80];
  TEST_ASSERT_EQUAL_size_t(41, format_error_count_line(out, sizeof out, "DIN1269", 120));
  TEST_ASSERT_EQUAL_STRING("lua error in DIN1269: 120 more not logged", out);
  TEST_ASSERT_EQUAL_size_t(0, format_error_count_line(out, 0, "X", 1));
  char small[8];
  TEST_ASSERT_EQUAL_size_t(7, format_error_count_line(small, sizeof small, nullptr, 1));
  TEST_ASSERT_EQUAL_STRING("lua err", small);
}

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_first_error_logged);
  RUN_TEST(test_same_text_counted_before_repeat_time);
  RUN_TEST(test_same_text_logged_at_repeat_time_with_count);
  RUN_TEST(test_changed_text_waits_for_the_gap);
  RUN_TEST(test_logged_change_becomes_the_reference);
  RUN_TEST(test_sources_are_independent);
  RUN_TEST(test_count_merges_repeats);
  RUN_TEST(test_take_due_reports_count_once);
  RUN_TEST(test_take_due_restarts_the_time);
  RUN_TEST(test_full_table_evicts_oldest_with_count);
  RUN_TEST(test_reset_forgets_sources);
  RUN_TEST(test_no_table_logs_every_error);
  RUN_TEST(test_times_wrap);
  RUN_TEST(test_count_saturates);
  RUN_TEST(test_text_hash);
  RUN_TEST(test_format_error_line);
  RUN_TEST(test_format_error_line_fits_long_text);
  RUN_TEST(test_format_error_line_tiny_buffer);
  RUN_TEST(test_format_error_count_line);
  return UNITY_END();
}
