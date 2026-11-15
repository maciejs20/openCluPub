// Native tests of lib object_settings settings_usr: the binary a:\SETTINGS.USR of the CLU (record header, CRC-32,
// MD5 hook, l_module_store_or_restore_data rule, restore stops, flush and its retry timing).
// Run: bash .claude/skills/openclu-coding/test.sh test_settings_usr

#include "object_settings/settings_usr.h"
#include "../../support/md5_ref.h"
#include "../../support/settings_file.h"

#include <unity.h>

#include <cstdint>
#include <cstring>
#include <vector>

namespace os = clu_objects::object_settings;

namespace
{

// A thermostat-like object: three fields at the CLU offsets of the TERMOSTAT record (normal @16, holiday @20,
// flags @24).
struct Thermo
{
  float normal = 21.0f;
  float holiday = 7.0f;
  std::uint8_t flags = 0;
  bool was_updated = false;
};

// store_or_restore of `t` as TERMOSTAT record `id` (all three fields hashed); returns its result.
bool update(Thermo &t, std::uint32_t id)
{
  os::Field fields[3] = {
      {&t.normal, 16, sizeof t.normal},
      {&t.holiday, 20, sizeof t.holiday},
      {&t.flags, 24, sizeof t.flags},
  };
  return os::store_or_restore(os::kTypeThermostat, id, fields, 3, 3, t.was_updated);
}

// Little-endian 32-bit value at `p`.
std::uint32_t le32(const std::uint8_t *p)
{
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

// Writes `v` little endian at `p`.
void put32(std::uint8_t *p, std::uint32_t v)
{
  for (int i = 0; i < 4; ++i)
  {
    p[i] = static_cast<std::uint8_t>(v >> (8 * i));
  }
}

// Number of open() calls the failing sink accepts before it fails, and the calls made.
int s_open_fails = 0;
int s_open_calls = 0;

// FileSink open that fails the first s_open_fails times.
bool failing_open(void *)
{
  s_open_calls += 1;
  if (s_open_calls <= s_open_fails)
  {
    return false;
  }
  test_support::settings_bytes().clear();
  return true;
}

// The failing sink over the in-memory file.
os::FileSink failing_sink()
{
  os::FileSink sink;
  sink.open = &failing_open;
  sink.write = &test_support::settings_write;
  return sink;
}

} // namespace

// Unity hook: no records and no file before each test.
void setUp()
{
  test_support::erase_settings();
  s_open_fails = 0;
  s_open_calls = 0;
}

// Unity hook: nothing to release.
void tearDown() {}

// CRC-32 check value of crc_32_buf and the MD5 hook (RFC 1321 vector "abc", pieces hash like one buffer).
void test_crc32_and_md5_vectors()
{
  const char *digits = "123456789";
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, os::crc32(reinterpret_cast<const std::uint8_t *>(digits), 9));
  const std::uint8_t abc_md5[16] = {0x90, 0x01, 0x50, 0x98, 0x3c, 0xd2, 0x4f, 0xb0,
                                    0xd6, 0x96, 0x3f, 0x7d, 0x28, 0xe1, 0x7f, 0x72};
  std::uint8_t out[16] = {};
  const os::Bytes one[1] = {{"abc", 3}};
  test_support::md5_parts(one, 1, out);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(abc_md5, out, 16);
  const os::Bytes parts[2] = {{"a", 1}, {"bc", 2}};
  test_support::md5_parts(parts, 2, out);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(abc_md5, out, 16);
}

// Header round trip: little endian fields, type at +8 with three zero bytes; set_size of the types.
void test_header_round_trip_and_sizes()
{
  os::Header h;
  h.next = 0x3ff80010u;
  h.prev = 0x3ff80020u;
  h.type = os::kTypeHarmonogram;
  h.crc = 0xdeadbeefu;
  h.id = 7;
  h.len = 1368;
  std::uint8_t raw[os::kHeaderSize] = {};
  os::encode_header(h, raw);
  TEST_ASSERT_EQUAL_HEX32(0x3ff80010u, le32(raw));
  TEST_ASSERT_EQUAL_UINT8(0x10, raw[8]);
  TEST_ASSERT_EQUAL_UINT8(0, raw[9]);
  TEST_ASSERT_EQUAL_UINT8(0, raw[11]);
  TEST_ASSERT_EQUAL_HEX32(0xdeadbeefu, le32(raw + 12));
  const os::Header back = os::parse_header(raw);
  TEST_ASSERT_EQUAL_UINT32(h.prev, back.prev);
  TEST_ASSERT_EQUAL_UINT8(h.type, back.type);
  TEST_ASSERT_EQUAL_UINT32(h.id, back.id);
  TEST_ASSERT_EQUAL_UINT32(h.len, back.len);
  TEST_ASSERT_EQUAL_UINT32(320, os::data_size(os::kTypeCalendar));
  TEST_ASSERT_EQUAL_UINT32(1368, os::data_size(os::kTypeHarmonogram));
  TEST_ASSERT_EQUAL_UINT32(28, os::data_size(os::kTypeThermostat));
  TEST_ASSERT_EQUAL_UINT32(328, os::data_size(os::kTypeEventScheduler));
  TEST_ASSERT_EQUAL_UINT32(0, os::data_size(0x05));
}

// l_module_store_or_restore_data: first update stores the om.lua values; after a restart the same om.lua values
// get the saved runtime values back (false), other om.lua values win (true); later updates store.
void test_store_or_restore_rule()
{
  Thermo t;
  TEST_ASSERT_TRUE(update(t, 3));
  TEST_ASSERT_TRUE(t.was_updated);
  t.normal = 23.5f;
  TEST_ASSERT_TRUE(update(t, 3));
  TEST_ASSERT_TRUE(test_support::flush_settings());
  TEST_ASSERT_TRUE(os::RestoreResult::Ok == test_support::restore_settings());
  Thermo same;
  TEST_ASSERT_FALSE(update(same, 3));
  TEST_ASSERT_EQUAL_FLOAT(23.5f, same.normal);
  test_support::restore_settings();
  Thermo other;
  other.normal = 19.0f;
  TEST_ASSERT_TRUE(update(other, 3));
  TEST_ASSERT_EQUAL_FLOAT(19.0f, other.normal);
  // Another id is another record.
  Thermo second;
  TEST_ASSERT_TRUE(update(second, 4));
  TEST_ASSERT_EQUAL_size_t(2, os::record_count());
}

// The file: records newest first, CRC over the data only; no change since the last flush writes nothing.
void test_flush_layout_and_no_change()
{
  Thermo a;
  Thermo b;
  update(a, 0);
  update(b, 1);
  TEST_ASSERT_TRUE(os::pending());
  TEST_ASSERT_TRUE(test_support::flush_settings());
  TEST_ASSERT_FALSE(os::pending());
  const std::vector<std::uint8_t> &file = test_support::settings_bytes();
  TEST_ASSERT_EQUAL_size_t(2 * (24 + 28), file.size());
  TEST_ASSERT_EQUAL_UINT32(1, le32(file.data() + 16));
  TEST_ASSERT_EQUAL_UINT32(0, le32(file.data() + 52 + 16));
  TEST_ASSERT_EQUAL_HEX32(os::crc32(file.data() + 24, 28), le32(file.data() + 12));
  test_support::settings_bytes().clear();
  TEST_ASSERT_TRUE(test_support::flush_settings());
  TEST_ASSERT_EQUAL_size_t(0, test_support::settings_bytes().size());
}

// A record length beyond the bytes left in the file stops the reading as ShortData before any allocation; a length
// of exactly the bytes left is still read.
void test_restore_refuses_huge_length()
{
  Thermo a;
  Thermo b;
  update(a, 0);
  update(b, 1);
  TEST_ASSERT_TRUE(test_support::flush_settings());
  const std::vector<std::uint8_t> good = test_support::settings_bytes();
  put32(test_support::settings_bytes().data() + 52 + 20, 0xFFFFFFF0u);
  TEST_ASSERT_TRUE(os::RestoreResult::ShortData == test_support::restore_settings());
  TEST_ASSERT_EQUAL_size_t(1, os::record_count());
  TEST_ASSERT_FALSE(os::pending());
  test_support::settings_bytes() = good;
  put32(test_support::settings_bytes().data() + 52 + 20, 28);
  TEST_ASSERT_TRUE(os::RestoreResult::Ok == test_support::restore_settings());
  TEST_ASSERT_EQUAL_size_t(2, os::record_count());
}

// Restore stops at a CRC error (the records before stay), at a short data part and at len 0xffffffff.
void test_restore_stops()
{
  Thermo a;
  Thermo b;
  update(a, 0);
  update(b, 1);
  TEST_ASSERT_TRUE(test_support::flush_settings());
  std::vector<std::uint8_t> good = test_support::settings_bytes();
  // Second record's data corrupted: one record kept.
  test_support::settings_bytes()[52 + 24] ^= 0xff;
  TEST_ASSERT_TRUE(os::RestoreResult::BadCrc == test_support::restore_settings());
  TEST_ASSERT_EQUAL_size_t(1, os::record_count());
  // Short data.
  test_support::settings_bytes() = good;
  test_support::settings_bytes().resize(good.size() - 3);
  TEST_ASSERT_TRUE(os::RestoreResult::ShortData == test_support::restore_settings());
  TEST_ASSERT_EQUAL_size_t(1, os::record_count());
  // End marker after the first record.
  test_support::settings_bytes() = good;
  put32(test_support::settings_bytes().data() + 52 + 20, os::kEndLength);
  TEST_ASSERT_TRUE(os::RestoreResult::Ok == test_support::restore_settings());
  TEST_ASSERT_EQUAL_size_t(1, os::record_count());
  TEST_ASSERT_FALSE(os::pending());
}

// A record of a type the panel does not use stays and is written back unchanged.
void test_foreign_record_is_kept()
{
  std::vector<std::uint8_t> file(24 + 8, 0);
  os::Header h;
  h.type = 0x2b;
  h.id = 0x00010002u;
  h.len = 8;
  for (int i = 0; i < 8; ++i)
  {
    file[24 + i] = static_cast<std::uint8_t>(i + 1);
  }
  h.crc = os::crc32(file.data() + 24, 8);
  os::encode_header(h, file.data());
  test_support::settings_bytes() = file;
  TEST_ASSERT_TRUE(os::RestoreResult::Ok == test_support::restore_settings());
  Thermo t;
  update(t, 0);
  TEST_ASSERT_TRUE(test_support::flush_settings());
  const std::vector<std::uint8_t> &out = test_support::settings_bytes();
  TEST_ASSERT_EQUAL_size_t(24 + 28 + 24 + 8, out.size());
  TEST_ASSERT_EQUAL_UINT8_ARRAY(file.data() + 8, out.data() + 52 + 8, 24 - 8 + 8);
}

// Flush tries: a failed open keeps the change pending; FlushTimer gives 4 tries 1 s apart, then the next period.
void test_flush_retries_and_timer()
{
  Thermo t;
  update(t, 0);
  s_open_fails = 3;
  const os::FileSink sink = failing_sink();
  os::FlushTimer timer;
  timer.start(0);
  TEST_ASSERT_FALSE(timer.due(14999));
  TEST_ASSERT_TRUE(timer.due(15000));
  std::uint32_t now = 15000;
  for (int i = 0; i < 3; ++i)
  {
    TEST_ASSERT_TRUE(timer.due(now));
    const bool ok = os::flush(sink);
    TEST_ASSERT_FALSE(ok);
    TEST_ASSERT_TRUE(os::pending());
    timer.done(ok, now);
    TEST_ASSERT_FALSE(timer.due(now + 999));
    now += 1000;
  }
  TEST_ASSERT_TRUE(timer.due(now));
  const bool ok = os::flush(sink);
  TEST_ASSERT_TRUE(ok);
  timer.done(ok, now);
  TEST_ASSERT_FALSE(os::pending());
  TEST_ASSERT_FALSE(timer.due(now + 1000));
  // Four failures: the series ends and the next one starts a period later.
  update(t, 0);
  t.normal = 30.0f;
  update(t, 0);
  s_open_calls = 0;
  s_open_fails = 10;
  std::uint32_t at = now + os::kFlushPeriodMs;
  for (int i = 0; i < 4; ++i)
  {
    TEST_ASSERT_TRUE(timer.due(at));
    timer.done(os::flush(sink), at);
    at += 1000;
  }
  TEST_ASSERT_FALSE(timer.due(at));
  TEST_ASSERT_TRUE(os::pending());
}

// Main Unity runner of the SETTINGS.USR tests.
int main()
{
  os::set_md5(&test_support::md5_parts);
  UNITY_BEGIN();
  RUN_TEST(test_crc32_and_md5_vectors);
  RUN_TEST(test_header_round_trip_and_sizes);
  RUN_TEST(test_store_or_restore_rule);
  RUN_TEST(test_flush_layout_and_no_change);
  RUN_TEST(test_restore_stops);
  RUN_TEST(test_restore_refuses_huge_length);
  RUN_TEST(test_foreign_record_is_kept);
  RUN_TEST(test_flush_retries_and_timer);
  return UNITY_END();
}
