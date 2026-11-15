// Purpose: host tests of the Polish device state texts of the panel screen (lib/ui/status_text), run on
// the PC: pio test -e native.  Covers every wake cause, reset reason and restart reason, unknown
// names, details after a name, null input and a short buffer, the crash escalation line and the startupPortal state
// words.
#include <unity.h>

#include "status_text.h"

// Unity hooks (no shared state).
void setUp() {}
void tearDown() {}

// Every wake cause name of the firmware has its Polish text.
void test_wake_cause_known_names()
{
  TEST_ASSERT_EQUAL_STRING("włączenie lub reset", status_text::wake_cause("power-on/reset"));
  TEST_ASSERT_EQUAL_STRING("dotyk ekranu", status_text::wake_cause("touch"));
  TEST_ASSERT_EQUAL_STRING("timer", status_text::wake_cause("timer"));
  TEST_ASSERT_EQUAL_STRING("inna", status_text::wake_cause("other"));
}

// An unknown wake cause is shown as it is; null gives an empty text.
void test_wake_cause_unknown_and_null()
{
  TEST_ASSERT_EQUAL_STRING("?", status_text::wake_cause("?"));
  TEST_ASSERT_EQUAL_STRING("", status_text::wake_cause(nullptr));
}

// Every reset reason name alone is replaced by its Polish text.
void test_reset_reason_names_alone()
{
  const char *pairs[][2] = {
      {"power-on", "włączenie zasilania"},       {"external reset", "przycisk reset"},
      {"software restart", "restart programowy"}, {"panic/exception", "awaria (wyjątek)"},
      {"interrupt watchdog", "watchdog przerwań"}, {"task watchdog", "watchdog zadań"},
      {"other watchdog", "watchdog"},             {"deep sleep wake", "wybudzenie z uśpienia"},
      {"brownout", "spadek napięcia"},            {"usb reset", "reset przez USB"},
      {"jtag reset", "reset przez JTAG"},         {"unknown", "nieznana"},
  };
  char out[64];
  for (const auto &p : pairs)
  {
    TEST_ASSERT_EQUAL_STRING(p[1], status_text::reset_reason(p[0], out, sizeof out));
  }
}

// The details after a reset reason name stay ("task watchdog (ui/ui_render)").
void test_reset_reason_keeps_details()
{
  char out[64];
  TEST_ASSERT_EQUAL_STRING("watchdog zadań (ui/ui_render)",
                           status_text::reset_reason("task watchdog (ui/ui_render)", out, sizeof out));
}

// "restart: <reason>" becomes the Polish restart reason; every reason of the firmware has one.
void test_reset_reason_restart_reasons()
{
  const char *pairs[][2] = {
      {"restart: user", "restart na żądanie"},
      {"restart: ota", "restart po aktualizacji"},
      {"restart: settings", "restart po zmianie ustawień"},
      {"restart: heap_low", "restart z braku pamięci"},
      {"restart: ota_rollback", "powrót do poprzedniego firmware"},
      {"restart: board_function", "restart po zmianie funkcji płytki"},
      {"restart: lua_script", "restart po błędzie skryptu"},
      {"restart: telnet", "restart z konsoli telnet (reset/killme)"},
  };
  char out[64];
  for (const auto &p : pairs)
  {
    TEST_ASSERT_EQUAL_STRING(p[1], status_text::reset_reason(p[0], out, sizeof out));
  }
}

// The restart after a change of net_uplink / ap_mode has its Polish text.
void test_reset_reason_net_uplink()
{
  char out[64];
  TEST_ASSERT_EQUAL_STRING("restart po zmianie łącza sieciowego",
                           status_text::reset_reason("restart: net_uplink", out, sizeof out));
}

// An unknown restart reason and an unknown reset text are copied unchanged.
void test_reset_reason_unknown_copied()
{
  char out[64];
  TEST_ASSERT_EQUAL_STRING("restart: none", status_text::reset_reason("restart: none", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("coś innego", status_text::reset_reason("coś innego", out, sizeof out));
}

// A name must end at a space or the end: "power-onx" is not "power-on".
void test_reset_reason_name_boundary()
{
  char out[64];
  TEST_ASSERT_EQUAL_STRING("power-onx", status_text::reset_reason("power-onx", out, sizeof out));
}

// Null text gives an empty result; a short buffer gets a cut, terminated text.
void test_reset_reason_null_and_short_buffer()
{
  char out[64];
  TEST_ASSERT_EQUAL_STRING("", status_text::reset_reason(nullptr, out, sizeof out));
  char small[9];
  TEST_ASSERT_EQUAL_STRING("watchdog", status_text::reset_reason("other watchdog", small, sizeof small));
  char tiny[6];
  TEST_ASSERT_EQUAL_STRING("watch", status_text::reset_reason("other watchdog", tiny, sizeof tiny));
}

// The restart after a Lua panic (Z-543) has its Polish text.
void test_reset_reason_lua_panic()
{
  char out[64];
  TEST_ASSERT_EQUAL_STRING("restart po awarii Lua (panic)",
                           status_text::reset_reason("restart: lua_panic", out, sizeof out));
}

// The restart after a grenton_identity change (Z-556) has the Polish text of web/js/openclu_page.js.
void test_reset_reason_identity()
{
  char out[96];
  TEST_ASSERT_EQUAL_STRING("restart po zmianie tożsamości w Object Managerze",
                           status_text::reset_reason("restart: identity", out, sizeof out));
}

// Crash escalation line: "nie" on a normal boot, the level and every part left out otherwise.
void test_safe_mode_line()
{
  char out[160];
  crash_escalation::Decision d;
  TEST_ASSERT_EQUAL_STRING("nie", status_text::safe_mode(d, out, sizeof out));
  d.level = crash_escalation::Level::Limited;
  d.disabled_mask = (1u << static_cast<unsigned>(crash_escalation::Subsystem::Grenton)) |
                    (1u << static_cast<unsigned>(crash_escalation::Subsystem::Plugins));
  TEST_ASSERT_EQUAL_STRING("częściowy, wył.: CLU, wtyczki", status_text::safe_mode(d, out, sizeof out));
  d.disabled_mask = 1u << static_cast<unsigned>(crash_escalation::Subsystem::Ui);
  d.web = crash_escalation::WebMode::Off;
  d.net = crash_escalation::NetMode::ApOnly;
  d.settings = crash_escalation::SettingsMode::Defaults;
  TEST_ASSERT_EQUAL_STRING("częściowy, wył.: ekran, WWW, sieć poza AP, zapisane ustawienia",
                           status_text::safe_mode(d, out, sizeof out));
  d.level = crash_escalation::Level::Rescue;
  d.disabled_mask = 0x07;
  d.web = crash_escalation::WebMode::Minimal;
  d.net = crash_escalation::NetMode::FactoryAp;
  d.settings = crash_escalation::SettingsMode::Stored;
  TEST_ASSERT_EQUAL_STRING("ratunkowy, wył.: CLU, wtyczki, ekran, część WWW, zapisana sieć",
                           status_text::safe_mode(d, out, sizeof out));
  char tiny[12];
  TEST_ASSERT_EQUAL_STRING("ratunkowy, ", status_text::safe_mode(d, tiny, sizeof tiny));
}

// Polish words of every registration state (the same as PORTAL_STATES in web/js/status.js) and an unknown value.
void test_portal_state_words()
{
  TEST_ASSERT_EQUAL_STRING("wyłączony", status_text::portal_state(portal_reg::State::Disabled));
  TEST_ASSERT_EQUAL_STRING("czeka na sieć", status_text::portal_state(portal_reg::State::Waiting));
  TEST_ASSERT_EQUAL_STRING("zła nazwa openClu", status_text::portal_state(portal_reg::State::BadSlug));
  TEST_ASSERT_EQUAL_STRING("adres spoza LAN", status_text::portal_state(portal_reg::State::BadAddress));
  TEST_ASSERT_EQUAL_STRING("szukam portalu", status_text::portal_state(portal_reg::State::Searching));
  TEST_ASSERT_EQUAL_STRING("nie znaleziono", status_text::portal_state(portal_reg::State::NotFound));
  TEST_ASSERT_EQUAL_STRING("zarejestrowany", status_text::portal_state(portal_reg::State::Registered));
  TEST_ASSERT_EQUAL_STRING("odrzucony", status_text::portal_state(portal_reg::State::Rejected));
  TEST_ASSERT_EQUAL_STRING("błąd połączenia", status_text::portal_state(portal_reg::State::Error));
  TEST_ASSERT_EQUAL_STRING("?", status_text::portal_state(static_cast<portal_reg::State>(42)));
}

// Runs every test of the device state texts.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_wake_cause_known_names);
  RUN_TEST(test_wake_cause_unknown_and_null);
  RUN_TEST(test_reset_reason_names_alone);
  RUN_TEST(test_reset_reason_keeps_details);
  RUN_TEST(test_reset_reason_restart_reasons);
  RUN_TEST(test_reset_reason_net_uplink);
  RUN_TEST(test_reset_reason_lua_panic);
  RUN_TEST(test_reset_reason_identity);
  RUN_TEST(test_safe_mode_line);
  RUN_TEST(test_reset_reason_unknown_copied);
  RUN_TEST(test_reset_reason_name_boundary);
  RUN_TEST(test_reset_reason_null_and_short_buffer);
  RUN_TEST(test_portal_state_words);
  return UNITY_END();
}
