// Tests of the board-dependent cpu_clock rules of the settings model (lib/core/settings_model, Z-1014): the default,
// validation and the load decision cpu_clock_at_load() with the Z-1012 revision on a board with and without automatic
// CPU clock lowering.  Run: bash .claude/skills/openclu-coding/test.sh core/test_settings_cpu_clock
#include <unity.h>

#include <ArduinoJson.h>

#include <cstdint>
#include <cstring>
#include <string>

#include "settings_model.h"

using settings::Error;
using settings::Settings;

namespace
{

// Seed of a board that lowers the CPU clock in "auto" (`cpu_auto` true) or not (the KC868-A8).
settings::Seed seed(bool cpu_auto)
{
  settings::Seed s = settings::factory_seed("openclu-01", 0, "pool.ntp.org");
  s.cpu_auto = cpu_auto;
  return s;
}

// Loads the stored record `json` the way config_store does: apply_stored_json() on the board defaults, then
// fallback_cpu_clock() of the board; `changed` gets the fallback result.  Fails the test on a refused record.
Settings load(const char *json, bool cpu_auto, bool &changed)
{
  const Settings defaults = settings::make_defaults(seed(cpu_auto));
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, json) == DeserializationError::Ok);
  Settings out;
  TEST_ASSERT_TRUE(settings::apply_stored_json(defaults, doc.as<JsonObjectConst>(), out).ok());
  changed = settings::fallback_cpu_clock(out, cpu_auto);
  return out;
}

} // namespace

// Resets nothing: every test builds its own settings.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// The default is "auto" on a board that lowers the clock and "240" on one that does not.
void test_default_per_board()
{
  TEST_ASSERT_EQUAL_STRING("auto", settings::make_defaults(seed(true)).cpu_clock);
  TEST_ASSERT_EQUAL_STRING("240", settings::make_defaults(seed(false)).cpu_clock);
}

// Transition table of cpu_clock_at_load(): stored value x revision (0 = before 2.0.0, 1 = current) x board.
void test_at_load_table()
{
  struct Row
  {
    const char *stored;
    uint8_t rev;
    bool cpu_auto;
    const char *expected;
  };
  const Row rows[] = {
      {"240", 0, true, "auto"},  {"240", 1, true, "240"},   {"auto", 0, true, "auto"}, {"auto", 1, true, "auto"},
      {"80", 0, true, "80"},     {"160", 1, true, "160"},   {"240", 0, false, "240"},  {"240", 1, false, "240"},
      {"auto", 0, false, "240"}, {"auto", 1, false, "240"}, {"80", 0, false, "80"},    {"160", 1, false, "160"},
  };
  for (const Row &r : rows)
  {
    TEST_ASSERT_EQUAL_STRING(r.expected, settings::cpu_clock_at_load(r.stored, r.rev, r.cpu_auto));
  }
}

// "auto" is refused with CpuClockUnavailable on a board that does not lower; 80/160/240 pass; every value passes on a
// board that lowers.
void test_validate_per_board()
{
  Settings s = settings::make_defaults(seed(true));
  std::strcpy(s.cpu_clock, "auto");
  const settings::ValidationResult r = settings::validate_cpu_clock(s, false);
  TEST_ASSERT_EQUAL(static_cast<int>(Error::CpuClockUnavailable), static_cast<int>(r.error));
  TEST_ASSERT_EQUAL_STRING("cpu_clock", r.field);
  TEST_ASSERT_TRUE(settings::validate_cpu_clock(s, true).ok());
  for (const char *v : {"80", "160", "240"})
  {
    std::strcpy(s.cpu_clock, v);
    TEST_ASSERT_TRUE(settings::validate_cpu_clock(s, false).ok());
  }
}

// The refusal has its own Polish message.
void test_unavailable_message()
{
  TEST_ASSERT_EQUAL_STRING("taktowanie auto niedostępne na tej płytce: 80, 160 albo 240",
                           settings::error_message(Error::CpuClockUnavailable));
}

// Load on a board without lowering: a stored "auto" (both revisions) and a pre-2.0.0 "240" all run as "240".
void test_load_no_auto_board()
{
  bool changed = false;
  TEST_ASSERT_EQUAL_STRING("240", load(R"({"cpu_clock":"auto","cpu_clock_rev":1})", false, changed).cpu_clock);
  TEST_ASSERT_TRUE(changed);
  TEST_ASSERT_EQUAL_STRING("240", load(R"({"cpu_clock":"auto"})", false, changed).cpu_clock);
  TEST_ASSERT_TRUE(changed);
  TEST_ASSERT_EQUAL_STRING("240", load(R"({"cpu_clock":"240"})", false, changed).cpu_clock);
  TEST_ASSERT_TRUE(changed);
  TEST_ASSERT_EQUAL_STRING("160", load(R"({"cpu_clock":"160","cpu_clock_rev":1})", false, changed).cpu_clock);
  TEST_ASSERT_FALSE(changed);
}

// Load on a board that lowers: the Z-1012 behaviour stays and the fallback changes nothing.
void test_load_auto_board_unchanged()
{
  bool changed = true;
  TEST_ASSERT_EQUAL_STRING("auto", load(R"({"cpu_clock":"240"})", true, changed).cpu_clock);
  TEST_ASSERT_FALSE(changed);
  TEST_ASSERT_EQUAL_STRING("240", load(R"({"cpu_clock":"240","cpu_clock_rev":1})", true, changed).cpu_clock);
  TEST_ASSERT_FALSE(changed);
}

// Round trip on a board without lowering: a stored "auto" loads as "240", is saved, and a fresh load of the saved
// record keeps "240" with no further change.
void test_round_trip_no_auto_board()
{
  bool changed = false;
  const Settings first = load(R"({"cpu_clock":"auto","cpu_clock_rev":1})", false, changed);
  TEST_ASSERT_TRUE(changed);
  JsonDocument saved;
  settings::to_json(first, saved.to<JsonObject>(), settings::Secrets::Include);
  std::string json;
  serializeJson(saved, json);
  const Settings second = load(json.c_str(), false, changed);
  TEST_ASSERT_EQUAL_STRING("240", second.cpu_clock);
  TEST_ASSERT_EQUAL_UINT8(settings::kCpuClockRev, second.cpu_clock_rev);
  TEST_ASSERT_FALSE(changed);
}

// Runs the suite.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_default_per_board);
  RUN_TEST(test_at_load_table);
  RUN_TEST(test_validate_per_board);
  RUN_TEST(test_unavailable_message);
  RUN_TEST(test_load_no_auto_board);
  RUN_TEST(test_load_auto_board_unchanged);
  RUN_TEST(test_round_trip_no_auto_board);
  return UNITY_END();
}
