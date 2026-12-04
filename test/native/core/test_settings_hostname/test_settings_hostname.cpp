// Tests of the board default hostname on a MAC read error (lib/core/settings_model: board_hostname(),
// move_default_hostname(), Z-1009): the plain default stays and is moved at a later start with a readable MAC.
// Run: bash .claude/skills/openclu-coding/test.sh test_settings_hostname

#include <unity.h>

#include <ArduinoJson.h>

#include "settings_model.h"

// Unity hook: the functions keep no state.
void setUp()
{
}

// Unity hook: nothing to release.
void tearDown()
{
}

// MAC read: the board's own name.
void test_board_hostname_mac_read()
{
  char name[settings::kHostnameMax + 1] = {};
  settings::board_hostname(true, 0x0c, name, sizeof name);
  TEST_ASSERT_EQUAL_STRING("openclu-0c", name);
}

// MAC not read: the plain shared default, never "openclu-00".
void test_board_hostname_mac_error()
{
  char name[settings::kHostnameMax + 1] = {};
  settings::board_hostname(false, 0x00, name, sizeof name);
  TEST_ASSERT_EQUAL_STRING("openclu", name);
}

// A stored "openclu" is not moved while the MAC is unread, and is moved at the next start with a readable MAC.
void test_move_retried_after_mac_error()
{
  JsonDocument doc;
  doc["hostname"] = "openclu";
  char name[settings::kHostnameMax + 1] = {};
  settings::board_hostname(false, 0x00, name, sizeof name);
  TEST_ASSERT_FALSE(settings::move_default_hostname(doc.as<JsonObject>(), name));
  TEST_ASSERT_EQUAL_STRING("openclu", doc["hostname"].as<const char *>());
  settings::board_hostname(true, 0x5a, name, sizeof name);
  TEST_ASSERT_TRUE(settings::move_default_hostname(doc.as<JsonObject>(), name));
  TEST_ASSERT_EQUAL_STRING("openclu-5a", doc["hostname"].as<const char *>());
}

// The plain default as the target is refused in any letter case.
void test_move_refuses_plain_target_any_case()
{
  JsonDocument doc;
  doc["hostname"] = "OpenClu";
  TEST_ASSERT_FALSE(settings::move_default_hostname(doc.as<JsonObject>(), "OPENCLU"));
  TEST_ASSERT_EQUAL_STRING("OpenClu", doc["hostname"].as<const char *>());
}

// Runs the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_board_hostname_mac_read);
  RUN_TEST(test_board_hostname_mac_error);
  RUN_TEST(test_move_retried_after_mac_error);
  RUN_TEST(test_move_refuses_plain_target_any_case);
  return UNITY_END();
}
