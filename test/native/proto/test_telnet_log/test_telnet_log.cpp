// Native tests of the telnet log queue (lib/proto/telnet_log telnet_log.cpp): level filters, telnet logging flag, date
// format, entry cut, overflow window and FIFO order, against the CLU 5.13.02 telnet_log functions.
// Run: bash .claude/skills/openclu-coding/test.sh test_telnet_log

#include <unity.h>
#include "telnet_log.h"
#include "board_types.h"
#include "bsp/boards/esp32s3_devkit/board_spec.h"
#include "bsp/boards/kc868_a8/board_spec.h"
#include <cstring>
#include <string>
#include <vector>

namespace
{
char g_storage[telnetlog::kQueueBytes];
telnetlog::Queue g_queue;

// Start time of each test: past the overflow window that is active for the first 1000 ms after start.
constexpr std::uint32_t kStartMs = 5000;

std::uint32_t s_mock_ms = 0;
// Mock monotonic clock of the queue.
std::uint32_t mock_now_ms() { return s_mock_ms; }

bool s_local_time_ok = true;
std::tm s_mock_tm = {};
// Mock local time; false when the test says the clock cannot be read.
bool mock_local_time(std::tm &out)
{
  if (!s_local_time_ok) return false;
  out = s_mock_tm;
  return true;
}

// Text of the oldest queued entry.
std::string front_text()
{
  return std::string(g_queue.front());
}
}

// Fresh queue at kStartMs with the mock date 2026-10-09 07:05:03.
void setUp()
{
  s_mock_ms = kStartMs;
  s_local_time_ok = true;
  std::memset(&s_mock_tm, 0, sizeof(s_mock_tm));
  s_mock_tm.tm_year = 2026 - 1900;
  s_mock_tm.tm_mon = 10 - 1;
  s_mock_tm.tm_mday = 9;
  s_mock_tm.tm_hour = 7;
  s_mock_tm.tm_min = 5;
  s_mock_tm.tm_sec = 3;

  std::memset(g_storage, 0, sizeof(g_storage));
  telnetlog::Clock clock = { mock_now_ms, mock_local_time };
  TEST_ASSERT_TRUE(g_queue.init(g_storage, sizeof(g_storage), clock));
}

// Nothing to release.
void tearDown() {}

// No storage is refused and nothing is queued.
void test_no_storage_refused()
{
  telnetlog::Queue q;
  telnetlog::Clock clock = { mock_now_ms, mock_local_time };
  char buf[16];
  TEST_ASSERT_FALSE(q.init(nullptr, sizeof(buf), clock));
  TEST_ASSERT_FALSE(q.init(buf, 0, clock));
  TEST_ASSERT_FALSE(q.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "abc"));
}

// A queue of 800 B (storage below the CLU size): 8 entries of 99 B fit (792 B), the ninth is dropped and counted; after
// the window an entry longer than the queue (900 B) is dropped too, a short one still fits.
void test_small_queue_limit()
{
  static char buf[800];
  telnetlog::Queue q;
  telnetlog::Clock clock = { mock_now_ms, mock_local_time };
  TEST_ASSERT_TRUE(q.init(buf, sizeof buf, clock));
  // The level change queues its own CLU line (as the CLU does); the test starts from an empty queue.
  q.set_user_level(telnetlog::kLevelInfo);
  q.clear();
  const std::string entry(98, 'y');
  for (int i = 0; i < 8; ++i)
  {
    TEST_ASSERT_TRUE(q.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", entry.c_str()));
  }
  TEST_ASSERT_EQUAL_size_t(792, q.used());
  TEST_ASSERT_FALSE(q.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", entry.c_str()));
  TEST_ASSERT_EQUAL_UINT32(1, q.dropped());
  q.clear();
  s_mock_ms = kStartMs + 1001;
  const std::string longer(899, 'z');
  TEST_ASSERT_FALSE(q.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", longer.c_str()));
  TEST_ASSERT_EQUAL_UINT32(2, q.dropped());
  s_mock_ms = kStartMs + 2002;
  TEST_ASSERT_TRUE(q.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "abc"));
  TEST_ASSERT_EQUAL_size_t(4, q.used());
}

// Storage above the CLU size keeps the CLU limit of 10 000 B.
void test_large_storage_keeps_clu_limit()
{
  static char buf[telnetlog::kQueueBytes + 200];
  telnetlog::Queue q;
  telnetlog::Clock clock = { mock_now_ms, mock_local_time };
  TEST_ASSERT_TRUE(q.init(buf, sizeof buf, clock));
  // The level change queues its own CLU line (as the CLU does); the test starts from an empty queue.
  q.set_user_level(telnetlog::kLevelInfo);
  q.clear();
  const std::string entry(98, 'y');
  for (int i = 0; i < 101; ++i)
  {
    TEST_ASSERT_TRUE(q.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", entry.c_str()));
  }
  TEST_ASSERT_FALSE(q.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", entry.c_str()));
  TEST_ASSERT_EQUAL_size_t(101 * 99, q.used());
}

// Fills a queue on `buf` of exactly `bytes` with 99-byte entries until one is refused; returns the bytes queued.
std::size_t fill_queue(char *buf, std::size_t bytes)
{
  telnetlog::Queue q;
  telnetlog::Clock clock = { mock_now_ms, mock_local_time };
  TEST_ASSERT_TRUE(q.init(buf, bytes, clock));
  q.set_user_level(telnetlog::kLevelInfo);
  q.clear();
  const std::string entry(98, 'y');
  while (q.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", entry.c_str()))
  {
  }
  return q.used();
}

// The board queue sizes (board_spec BufferLimits::telnet_queue_bytes) are the queue limits: the S3 board and the
// KC868-A8 keep the CLU's 10 000 B (101 entries of 99 B); a smaller queue holds fewer entries (800 B: 8).
void test_board_queue_sizes()
{
  constexpr std::size_t kS3 = board_spec::esp32s3_devkit::kSpec.limits.buffers.telnet_queue_bytes;
  constexpr std::size_t kKc = board_spec::kc868_a8::kSpec.limits.buffers.telnet_queue_bytes;
  static_assert(kS3 == telnetlog::kQueueBytes, "S3 board: the CLU queue");
  static_assert(kKc == telnetlog::kQueueBytes, "KC868-A8: the CLU queue");
  static char s3[kS3];
  static char small[800];
  TEST_ASSERT_EQUAL_size_t(101 * 99, fill_queue(s3, sizeof s3));
  TEST_ASSERT_EQUAL_size_t(8 * 99, fill_queue(small, sizeof small));
}

// Level names as the CLU prints them.
void test_level_names()
{
  TEST_ASSERT_EQUAL_STRING("OFF", telnetlog::level_name(0));
  TEST_ASSERT_EQUAL_STRING("ERROR", telnetlog::level_name(1));
  TEST_ASSERT_EQUAL_STRING("WARNING", telnetlog::level_name(2));
  TEST_ASSERT_EQUAL_STRING("INFO", telnetlog::level_name(3));
  TEST_ASSERT_EQUAL_STRING("DEBUG", telnetlog::level_name(4));
  TEST_ASSERT_EQUAL_STRING("UNKNOWN", telnetlog::level_name(5));
}

// Both levels off: user and developer entries dropped, CLU entries kept.
void test_level_off_drops_user_and_dev_logs()
{
  TEST_ASSERT_EQUAL(0, g_queue.user_level());
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelError, false, "err"));
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::Developer, telnetlog::kLevelError, false, "err"));
  TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::Clu, telnetlog::kLevelClu, false, "system"));

  std::string_view sv = g_queue.front();
  TEST_ASSERT_EQUAL_size_t(6, sv.size());
  TEST_ASSERT_EQUAL_STRING("system", std::string(sv).c_str());
}

// User level WARNING: error and warning pass, info and developer entries do not.
void test_level_warning()
{
  g_queue.set_user_level(telnetlog::kLevelWarning);
  g_queue.clear();

  TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelError, false, "err"));
  TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelWarning, false, "warn"));
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "info"));
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::Developer, telnetlog::kLevelError, false, "dev_err"));

  std::string_view sv1 = g_queue.front();
  TEST_ASSERT_EQUAL_STRING("err", std::string(sv1).c_str());
  g_queue.pop();

  std::string_view sv2 = g_queue.front();
  TEST_ASSERT_EQUAL_STRING("warn", std::string(sv2).c_str());
  g_queue.pop();

  TEST_ASSERT_TRUE(g_queue.front().empty());
}

// Date prefix in the CLU format.
void test_date_formatting()
{
  g_queue.set_user_level(telnetlog::kLevelInfo);
  g_queue.clear();

  TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelInfo, true, "[INFO] abc\n"));
  std::string_view sv = g_queue.front();
  TEST_ASSERT_EQUAL_STRING("2026-10-09 07:05:03 [INFO] abc\n", std::string(sv).c_str());

  // The CLU prints the date of its clock also when it was never set; openClu without a readable clock prints
  // the date of time 0.
  g_queue.clear();
  s_local_time_ok = false;
  TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelInfo, true, "[INFO] abc\n"));
  sv = g_queue.front();
  TEST_ASSERT_EQUAL_STRING("1970-01-01 00:00:00 [INFO] abc\n", std::string(sv).c_str());
}

// A changed user level queues the CLU line once; an invalid level is ignored.
void test_set_user_level()
{
  g_queue.set_user_level(telnetlog::kLevelInfo);
  std::string_view sv = g_queue.front();
  TEST_ASSERT_EQUAL_STRING("2026-10-09 07:05:03 [CLU] User logging level changed to: INFO\n", std::string(sv).c_str());

  g_queue.clear();
  g_queue.set_user_level(telnetlog::kLevelInfo);
  TEST_ASSERT_TRUE(g_queue.front().empty());

  g_queue.set_user_level(7);
  TEST_ASSERT_EQUAL(telnetlog::kLevelInfo, g_queue.user_level());
  TEST_ASSERT_TRUE(g_queue.front().empty());
}

// A long entry is cut to 999 characters ending with a newline.
void test_long_entry_truncation()
{
  g_queue.set_user_level(telnetlog::kLevelInfo);
  g_queue.clear();

  std::string long_str(2000, 'x');
  TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", long_str.c_str()));

  std::string_view sv = g_queue.front();
  TEST_ASSERT_EQUAL_size_t(999, sv.size());
  TEST_ASSERT_EQUAL_CHAR('\n', sv[998]);
}

// An entry of exactly 999 characters gets the newline at index 998.
void test_entry_999_chars_ends_with_newline()
{
  g_queue.set_user_level(telnetlog::kLevelInfo);
  g_queue.clear();

  std::string str(999, 'x');
  TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", str.c_str()));

  std::string_view sv = g_queue.front();
  TEST_ASSERT_EQUAL_size_t(999, sv.size());
  TEST_ASSERT_EQUAL_CHAR('x', sv[997]);
  TEST_ASSERT_EQUAL_CHAR('\n', sv[998]);
}

// Overflow of the 10000-byte queue counts a drop and opens the 1000 ms window (inclusive).
void test_overflow_and_overload_window()
{
  g_queue.set_user_level(telnetlog::kLevelInfo);
  g_queue.clear();

  std::string entry(98, 'y');
  for (int i = 0; i < 101; ++i)
  {
    TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", entry.c_str()));
  }

  TEST_ASSERT_EQUAL_size_t(101 * 99, g_queue.used());
  TEST_ASSERT_EQUAL_UINT32(0, g_queue.dropped());

  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", entry.c_str()));
  TEST_ASSERT_EQUAL_UINT32(1, g_queue.dropped());

  // The window includes 1000 ms (tickstamp_is_timeout: elapsed > 1000).
  g_queue.pop();
  s_mock_ms = kStartMs + 999;
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", entry.c_str()));
  s_mock_ms = kStartMs + 1000;
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::Clu, telnetlog::kLevelClu, false, "%s", entry.c_str()));
  s_mock_ms = kStartMs + 1001;
  TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", entry.c_str()));
}

// The overflow time starts at 0: entries in the first 1000 ms after start are dropped, CLU lines too.
void test_overload_window_active_at_boot()
{
  s_mock_ms = 0;
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::Clu, telnetlog::kLevelClu, false, "a"));
  s_mock_ms = 999;
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::Clu, telnetlog::kLevelClu, false, "b"));
  s_mock_ms = 1000;
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::Clu, telnetlog::kLevelClu, false, "c"));
  s_mock_ms = 1001;
  TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::Clu, telnetlog::kLevelClu, false, "d"));
  TEST_ASSERT_EQUAL_STRING("d", front_text().c_str());
  TEST_ASSERT_EQUAL_UINT32(0, g_queue.dropped());
}

// clear() keeps the overflow time like _delete_all_logs.
void test_clear_keeps_overload_window()
{
  g_queue.set_user_level(telnetlog::kLevelInfo);
  g_queue.clear();
  std::string entry(998, 'q');
  for (int i = 0; i < 10; ++i)
  {
    TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", entry.c_str()));
  }
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", entry.c_str()));
  g_queue.clear();
  s_mock_ms = kStartMs + 500;
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::Clu, telnetlog::kLevelClu, false, "x"));
}

// TelnetLogLevelDev: a changed developer level queues the CLU line, developer entries follow it, logging is on.
void test_dev_level()
{
  g_queue.set_dev_level(telnetlog::kLevelWarning);
  TEST_ASSERT_EQUAL(telnetlog::kLevelWarning, g_queue.dev_level());
  TEST_ASSERT_TRUE(g_queue.enabled());
  TEST_ASSERT_EQUAL_STRING("2026-10-09 07:05:03 [CLU] Developer logging level changed to: WARNING\n",
                           front_text().c_str());
  g_queue.clear();
  TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::Developer, telnetlog::kLevelWarning, false, "w"));
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::Developer, telnetlog::kLevelInfo, false, "i"));
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelError, false, "u"));
  g_queue.set_dev_level(5);
  TEST_ASSERT_EQUAL(telnetlog::kLevelWarning, g_queue.dev_level());
  g_queue.set_dev_level(telnetlog::kLevelOff);
  TEST_ASSERT_FALSE(g_queue.enabled());
}

// Gate with both levels off: telnet logging is off, only CLU lines pass; either level on turns it on.
void test_logging_flag_follows_levels()
{
  TEST_ASSERT_FALSE(g_queue.enabled());
  TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::Clu, telnetlog::kLevelClu, false, "clu"));
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelError, false, "user"));
  g_queue.set_user_level(telnetlog::kLevelError);
  TEST_ASSERT_TRUE(g_queue.enabled());
  g_queue.set_user_level(telnetlog::kLevelOff);
  TEST_ASSERT_FALSE(g_queue.enabled());
  g_queue.clear();
  TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::Clu, telnetlog::kLevelClu, false, "still"));
  TEST_ASSERT_EQUAL_STRING("still", front_text().c_str());
}

// Emergency mode forces logging on with both levels off; only CLU lines pass then; a level write that leaves both
// OFF (even unchanged) turns it off like telnet_log_set_level; force_logging(false) follows the levels again.
void test_force_logging()
{
  g_queue.force_logging(true);
  TEST_ASSERT_TRUE(g_queue.enabled());
  TEST_ASSERT_FALSE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelError, false, "user"));
  TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::Clu, telnetlog::kLevelClu, false, "clu"));
  g_queue.set_user_level(telnetlog::kLevelOff);
  TEST_ASSERT_FALSE(g_queue.enabled());
  g_queue.force_logging(true);
  g_queue.set_user_level(9);
  TEST_ASSERT_TRUE(g_queue.enabled());
  g_queue.force_logging(false);
  TEST_ASSERT_FALSE(g_queue.enabled());
  g_queue.set_user_level(telnetlog::kLevelDebug);
  g_queue.force_logging(false);
  TEST_ASSERT_TRUE(g_queue.enabled());
}

// FIFO order over many wraps of the storage.
void test_fifo_many_wraps()
{
  g_queue.set_user_level(telnetlog::kLevelInfo);
  g_queue.clear();

  std::string entry(498, 'z');
  for (int i = 0; i < 100; ++i)
  {
    std::string custom_entry = entry;
    std::string index_str = std::to_string(i);
    std::memcpy(&custom_entry[0], index_str.c_str(), index_str.size());

    TEST_ASSERT_TRUE(g_queue.log(telnetlog::Type::User, telnetlog::kLevelInfo, false, "%s", custom_entry.c_str()));

    std::string_view sv = g_queue.front();
    TEST_ASSERT_EQUAL_size_t(498, sv.size());
    std::string expected_prefix = index_str;
    TEST_ASSERT_EQUAL_INT(0, std::memcmp(sv.data(), expected_prefix.c_str(), expected_prefix.size()));

    g_queue.pop();
  }

  TEST_ASSERT_EQUAL_UINT32(0, g_queue.dropped());
}

// Runs the telnet log queue tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_no_storage_refused);
  RUN_TEST(test_small_queue_limit);
  RUN_TEST(test_large_storage_keeps_clu_limit);
  RUN_TEST(test_board_queue_sizes);
  RUN_TEST(test_level_names);
  RUN_TEST(test_level_off_drops_user_and_dev_logs);
  RUN_TEST(test_level_warning);
  RUN_TEST(test_date_formatting);
  RUN_TEST(test_set_user_level);
  RUN_TEST(test_long_entry_truncation);
  RUN_TEST(test_entry_999_chars_ends_with_newline);
  RUN_TEST(test_overflow_and_overload_window);
  RUN_TEST(test_fifo_many_wraps);
  RUN_TEST(test_overload_window_active_at_boot);
  RUN_TEST(test_clear_keeps_overload_window);
  RUN_TEST(test_dev_level);
  RUN_TEST(test_logging_flag_follows_levels);
  RUN_TEST(test_force_logging);
  return UNITY_END();
}
