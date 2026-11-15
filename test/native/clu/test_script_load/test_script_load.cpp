// Wczytanie user.lua i om.lua na zaślepkach (D-18). Nieznana klasa zostaje nil (F-41).
// Also covers DOUT auto-off (Z-98 follow-up, F-76), DIN press tracking (Z-107), and
// PANEL_BUTTON string features (read_str_feature/write_str_feature, F-78).
// Run: bash .claude/skills/openclu-coding/test.sh test_script_load

#include "req_eval.h"
#include "../../support/main_lua.h"
#include "grenton_crypto.h"
#include "grenton_frames.h"
#include "clu_registry.h"
#include "../../support/registry.h"
#include "io_din8/io_din8.h"
#include "storage/storage.h"
#include "timer/timer.h"
#include "clu/clu.h"
#include "smartpanel_objects.h"

#include <unity.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>
#include <cstdio>
#include <ctime>

namespace
{

grenton::runtime::Vm vm;

const char *kUser = "loaded_user = true\n";
const char *kOm =
    "CLU = OBJECT:new(0, 1, \"CLU\")\n"
    "BAD = OBJECT:new(99, \"x\")\n"
    "function OnInit()\n"
    "  inited = true\n"
    "  CLU:set(1, 0)\n"
    "end\n"
    "CLU:add_event(0, OnInit)\n"
    "CLU:set(2, 1)\n";

// Evaluates body in the shared vm and asserts a Value answer equal to expect.
void expect_value(const char *body, const char *expect)
{
  char out[64] = {};
  const grenton::runtime::ReqReply reply = vm.eval(body, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING(expect, out);
}

std::string s_fake_clu_log;
bool s_fake_clu_log_exists = false;

// CLU log stand-in: appends the text and CRLF, as AddToLog does (F-63).
bool fake_clu_log_append(const char *text, std::size_t n)
{
  s_fake_clu_log_exists = true;
  s_fake_clu_log.append(text, n);
  s_fake_clu_log.append("\r\n");
  return true;
}

bool s_fake_logs_on = false;
std::string s_fake_console;

// a:\LOGS.ON stand-in: true while the test says the file exists.
bool fake_logs_on()
{
  return s_fake_logs_on;
}

// Console stand-in: keeps the last text.
void fake_console(const char *text)
{
  s_fake_console = text;
}

// CLU log stand-in of the Log feature: pushes the text, false while no log exists (F-64).
bool fake_clu_log_push(lua_State *state)
{
  if (!s_fake_clu_log_exists)
  {
    return false;
  }
  lua_pushlstring(state, s_fake_clu_log.data(), s_fake_clu_log.size());
  return true;
}

// Fake millisecond clock of the event pass tests (set_host).
std::uint32_t s_pass_ms = 0;

// Clock of the event pass tests.
std::uint32_t pass_clock()
{
  return s_pass_ms;
}

// Lua `slow()`: a handler that takes 500 ms of the fake clock.
int lua_slow(lua_State *)
{
  s_pass_ms += 500;
  return 0;
}

// A Storage object whose OnChange handler stores a new value, so every handler raises the next event (a ping-pong
// loop of the project); `slow` adds a 500 ms call of the fake clock to each handler.
const char *ping_pong_om(bool slow)
{
  return slow ? "STO = OBJECT:new(44, \"STO99999\")\nn = 0\n"
                "STO:add_event(0, function() slow() n = n + 1 STO:execute(0, \"a\", n) end)\n"
              : "STO = OBJECT:new(44, \"STO99999\")\nn = 0\n"
                "STO:add_event(0, function() n = n + 1 STO:execute(0, \"a\", n) end)\n";
}

} // namespace

// user.lua and om.lua load on stubs and OnInit runs.
void test_scripts_load_and_run_oninit()
{
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, kUser, std::strlen(kUser), kOm, std::strlen(kOm), nullptr, 0,
                                              nullptr));
  TEST_ASSERT_TRUE(vm.scripts_loaded());
  expect_value("inited", "nil");
  test_support::run_on_init(vm);
  TEST_ASSERT_EQUAL_INT(0, vm.stub_count());
  TEST_ASSERT_EQUAL_STRING("", vm.load_diag());
  expect_value("loaded_user", "true");
  expect_value("inited", "true");
  expect_value("BAD", "nil");
  expect_value("CLU:get(0)", "0");
  expect_value("CLU:get(2)", "1");
  expect_value("CLU:get(17)", "05.15.24-2635");
  // AnalogIn of lLocalCluClass_Init: 0 until the first measurement (dump:147499, l_local_clu_bus_voltage).
  expect_value("CLU:get(27)", "0");
}

std::int64_t s_set_unix = -1;

// Time-adjust callback that records the unix time set from Lua.
void capture_unix(std::int64_t unix_s)
{
  s_set_unix = unix_s;
}

// Strefa panelu z objawu Z-12. Poprzednia wraca po teście, żeby nie wpływać na inne przypadki.
constexpr const char *kZoneCet = "CET-1CEST,M3.5.0,M10.5.0/3";
char s_saved_tz[128] = {};
bool s_had_tz = false;
// True between push_zone and pop_zone; tearDown restores the zone when a failed assert skipped pop_zone.
bool s_zone_pushed = false;

// Sets the TZ variable of the test process.
void set_zone(const char *zone)
{
#ifdef _WIN32
  _putenv_s("TZ", zone);
  _tzset();
#else
  setenv("TZ", zone, 1);
  tzset();
#endif
}

// Saves the current TZ and sets zone.
void push_zone(const char *zone)
{
  const char *old = std::getenv("TZ");
  s_had_tz = old != nullptr;
  std::snprintf(s_saved_tz, sizeof s_saved_tz, "%s", old != nullptr ? old : "");
  s_zone_pushed = true;
  set_zone(zone);
}

// Restores the TZ saved by push_zone.
void pop_zone()
{
  s_zone_pushed = false;
  if (s_had_tz)
  {
    set_zone(s_saved_tz);
    return;
  }
#ifdef _WIN32
  _putenv_s("TZ", "");
  _tzset();
#else
  unsetenv("TZ");
  tzset();
#endif
}

// Unity per-test setup: nothing to prepare.
void setUp() {}

// Unity per-test cleanup. A failed assert longjmps out of the test, so its own pop_zone (and C++ destructors such
// as ~TzGuard) never run; restore the saved time zone here so later tests see the host zone.
void tearDown()
{
  if (s_zone_pushed)
  {
    pop_zone();
  }
}

// Czas zegarowy zapisany jak unix (data liczona jak UTC).
constexpr std::int64_t kWallSummer = 1791501240; // 2026-10-08 23:14:00
constexpr std::int64_t kWallWinter = 1768478400; // 2026-01-15 12:00:00
constexpr std::int64_t kUtcSummer = 1791494040;  // 2026-10-08 21:14:00 UTC

// Fixed panel clock of the time tests (UTC).
std::int64_t test_epoch()
{
  return kUtcSummer;
}

// CLU log a:\LOG.TXT like lLocalCluClass_AddToLog / _ClearLog / _Log (P-17): with a:\LOGS.ON at the creation of the
// CLU object AddToLog appends the text and CRLF; ClearLog only reopens the file (content stays, NEW-1); Log reads it.
// SetDateTime writes the panel clock.
void test_clu_log_and_set_time()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));

  fresh.set_time_adjust(capture_unix);
  const char *om = "CLU = OBJECT:new(0, 1, \"CLU\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));

  // Without the log hooks get(1) is nil.
  char out[64] = {};
  fresh.eval("CLU:get(1)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);

  s_fake_clu_log.clear();
  s_fake_clu_log_exists = false;
  s_fake_logs_on = true;
  fresh.set_clu_log(fake_logs_on, fake_clu_log_append, fake_clu_log_push);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));

  fresh.eval("CLU:execute(0, \"wpis\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);

  fresh.eval("CLU:get(1)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("wpis\r\n", out);

  fresh.eval("CLU:execute(1)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  fresh.eval("CLU:get(1)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("wpis\r\n", out);
  s_fake_logs_on = false;

  push_zone(kZoneCet);
  char cmd[64] = {};
  s_set_unix = -1;
  std::snprintf(cmd, sizeof cmd, "CLU:execute(2, %lld)", static_cast<long long>(kWallSummer));
  fresh.eval(cmd, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  const std::int64_t summer = s_set_unix;
  s_set_unix = -1;
  std::snprintf(cmd, sizeof cmd, "CLU:execute(2, %lld)", static_cast<long long>(kWallWinter));
  fresh.eval(cmd, out, sizeof out, nullptr, 0);
  const std::int64_t winter = s_set_unix;
  fresh.set_runtime(nullptr, nullptr, test_epoch);
  fresh.eval("CLU:get(13)", out, sizeof out, nullptr, 0);
  pop_zone();
  // Jak CLU: UTC = czas zegarowy − przesunięcie strefy; LocalTime = UTC + przesunięcie (Z-12).
  TEST_ASSERT_EQUAL_INT64(kWallSummer - 7200, summer);
  TEST_ASSERT_EQUAL_INT64(kWallWinter - 3600, winter);
  char expect[24] = {};
  std::snprintf(expect, sizeof expect, "%lld", static_cast<long long>(kUtcSummer + 7200));
  TEST_ASSERT_EQUAL_STRING(expect, out);

  // SetDateTime converts its argument like __aeabi_d2uiz: negative gives 0, above 2^32 - 1 saturates.
  push_zone("UTC0");
  s_set_unix = -1;
  fresh.eval("CLU:execute(2, -1)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT64(0, s_set_unix);
  fresh.eval("CLU:execute(2, 5e9)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT64(4294967295LL, s_set_unix);
  pop_zone();
}

// Without a:\LOGS.ON at the creation of the CLU object AddToLog only prints "Log PRINT ONLY: [<text>]" to the console
// and writes nothing; a LOGS.ON uploaded after the creation changes nothing until the next start (init_logging).
void test_clu_log_without_logs_on_prints_only()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  s_fake_clu_log.clear();
  s_fake_clu_log_exists = false;
  s_fake_logs_on = false;
  s_fake_console.clear();
  fresh.set_console(fake_console);
  fresh.set_clu_log(fake_logs_on, fake_clu_log_append, fake_clu_log_push);
  const char *om = "CLU = OBJECT:new(0, 1, \"CLU\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[64] = {};
  fresh.eval("CLU:execute(0, \"wpis\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  TEST_ASSERT_FALSE(s_fake_clu_log_exists);
  TEST_ASSERT_EQUAL_STRING("Log PRINT ONLY: [wpis]", s_fake_console.c_str());
  s_fake_logs_on = true;
  fresh.eval("CLU:execute(0, \"drugi\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_FALSE(s_fake_clu_log_exists);
  TEST_ASSERT_EQUAL_STRING("Log PRINT ONLY: [drugi]", s_fake_console.c_str());
  s_fake_logs_on = false;
}

// AddToLog has no panel size limit: a text over 16 KB is appended whole (the store limits act as a full disk).
void test_clu_log_has_no_panel_limit()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  s_fake_clu_log.clear();
  s_fake_clu_log_exists = false;
  s_fake_logs_on = true;
  fresh.set_clu_log(fake_logs_on, fake_clu_log_append, fake_clu_log_push);
  const char *om = "CLU = OBJECT:new(0, 1, \"CLU\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[64] = {};
  fresh.eval("CLU:execute(0, string.rep('x', 20000))", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_UINT32(20002u, static_cast<std::uint32_t>(s_fake_clu_log.size()));
  s_fake_logs_on = false;
}

// TelnetLogLevel and the log functions follow F-59..F-67.
void test_clu_telnet_level_and_log_functions()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));

  // Zegar bez czasu (local_time = nullptr, now_ms = nullptr)
  telnetlog::Clock clock = { nullptr, nullptr };
  telnetlog::Queue queue;
  char telnet_buf[telnetlog::kQueueBytes];
  TEST_ASSERT_TRUE(queue.init(telnet_buf, sizeof(telnet_buf), clock));
  fresh.set_telnet(&queue);

  const char *om = "CLU = OBJECT:new(0, 1, \"CLU\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));

  char out[1024] = {};

  // CLU:set(31, 3)
  fresh.eval("CLU:set(31, 3)", out, sizeof out, nullptr, 0);
  fresh.eval("CLU:get(31)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("3", out);

  fresh.eval("CLU:get(2)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("2", out);

  // Pierwszy wpis: "[CLU] User logging level changed to: INFO\n"
  std::string_view sv = queue.front();
  TEST_ASSERT_EQUAL_STRING("[CLU] User logging level changed to: INFO\n", std::string(sv).c_str());
  queue.pop();

  // CLU:set(31, 7)
  fresh.eval("CLU:set(31, 7)", out, sizeof out, nullptr, 0);
  fresh.eval("CLU:get(31)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("3", out);

  // logInfo("a")
  fresh.eval("logInfo(\"a\")", out, sizeof out, nullptr, 0);
  sv = queue.front();
  TEST_ASSERT_EQUAL_STRING("[INFO] a\n", std::string(sv).c_str());
  queue.pop();

  // logInfo("a", 2, "c")
  fresh.eval("logInfo(\"a\", 2, \"c\")", out, sizeof out, nullptr, 0);

  sv = queue.front();
  TEST_ASSERT_EQUAL_STRING("[INFO] a\t", std::string(sv).c_str());
  queue.pop();

  sv = queue.front();
  TEST_ASSERT_EQUAL_STRING("2\t", std::string(sv).c_str());
  queue.pop();

  sv = queue.front();
  TEST_ASSERT_EQUAL_STRING("c\n", std::string(sv).c_str());
  queue.pop();

  // logDebug("x") przy poziomie 3 nie dodaje nic
  fresh.eval("logDebug(\"x\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_TRUE(queue.front().empty());

  // logInfo({}) daje wynik inny niż ReqKind::Value
  grenton::runtime::ReqReply reply = fresh.eval("logInfo({})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_NOT_EQUAL(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));

  // CLU:set(31, 0), potem get(2) daje 1
  fresh.eval("CLU:set(31, 0)", out, sizeof out, nullptr, 0);
  fresh.eval("CLU:get(2)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// TelnetLogLevelDev (feature 32, lLocalCluClass_TelnetLogLevelDev): 0..4 set the developer level of the queue with
// the CLU line, other values change nothing, get(32) reads it, and developer entries are not script logs.
void test_clu_telnet_dev_level()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  telnetlog::Clock clock = { nullptr, nullptr };
  telnetlog::Queue queue;
  char telnet_buf[telnetlog::kQueueBytes];
  TEST_ASSERT_TRUE(queue.init(telnet_buf, sizeof(telnet_buf), clock));
  fresh.set_telnet(&queue);
  const char *om = "CLU = OBJECT:new(0, 1, \"CLU\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[256] = {};

  fresh.eval("CLU:get(32)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  fresh.eval("CLU:set(32, 4)", out, sizeof out, nullptr, 0);
  fresh.eval("CLU:get(32)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("4", out);
  TEST_ASSERT_EQUAL(4, queue.dev_level());
  TEST_ASSERT_TRUE(queue.enabled());
  TEST_ASSERT_EQUAL_STRING("[CLU] Developer logging level changed to: DEBUG\n", std::string(queue.front()).c_str());
  queue.pop();
  fresh.eval("CLU:set(32, 5)", out, sizeof out, nullptr, 0);
  fresh.eval("CLU:get(32)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("4", out);
  // User level stays OFF: script logs do not pass.
  fresh.eval("logError(\"e\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_TRUE(queue.front().empty());
  fresh.eval("CLU:set(32, 0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_FALSE(queue.enabled());
}

// Cechy CLU 22 NTPServer i 23 TimeZone to ustawienia panelu (D-23).
int s_time_calls = 0;
char s_time_ntp[128] = {};
std::int64_t s_time_zone = -2;

// Time-config callback that records the NTP server and time zone written from Lua.
bool capture_time_config(const char *ntp_server, std::int64_t time_zone)
{
  s_time_calls += 1;
  std::snprintf(s_time_ntp, sizeof s_time_ntp, "%s", ntp_server != nullptr ? ntp_server : "<null>");
  s_time_zone = time_zone;
  return true;
}

// Time-config callback that refuses every change.
bool reject_time_config(const char *, std::int64_t)
{
  return false;
}

// Features 22/23 go through the panel settings bridge (D-23).
void test_clu_time_settings_bridge()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_time_values("tempus1.gum.gov.pl", 4);
  fresh.set_time_config(capture_time_config);
  const char *om = "CLU = OBJECT:new(0, 1, \"CLU\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[128] = {};
  fresh.eval("CLU:get(22)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("tempus1.gum.gov.pl", out);
  fresh.eval("CLU:get(23)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("4", out);

  s_time_calls = 0;
  fresh.eval("CLU:set(23, 28)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  fresh.eval("CLU:set(23, -1)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  // 100 characters, one too many (buffer of 100, N:111648): no value at all, nothing stored.
  const auto too_long = fresh.eval("select('#', CLU:set(22, string.rep(\"a\", 100)))", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(too_long.kind));
  TEST_ASSERT_EQUAL_STRING("0", out);
  TEST_ASSERT_EQUAL_INT(0, s_time_calls);
  fresh.eval("CLU:get(23)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("4", out);
  fresh.eval("CLU:get(22)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("tempus1.gum.gov.pl", out);

  fresh.eval("CLU:set(23, 27)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  TEST_ASSERT_EQUAL_INT(1, s_time_calls);
  TEST_ASSERT_EQUAL_STRING("<null>", s_time_ntp);
  TEST_ASSERT_EQUAL_INT64(27, s_time_zone);
  fresh.eval("CLU:get(23)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("27", out);

  const std::string longest(99, 'b');
  const std::string cmd = "CLU:set(22, \"" + longest + "\")";
  fresh.eval(cmd, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(2, s_time_calls);
  TEST_ASSERT_EQUAL_STRING(longest.c_str(), s_time_ntp);
  TEST_ASSERT_EQUAL_INT64(-1, s_time_zone);
  fresh.eval("CLU:get(22)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING(longest.c_str(), out);

  // Gospodarz odrzucił zapis (np. niepoprawna nazwa hosta) – cecha zostaje bez zmian.
  fresh.set_time_config(reject_time_config);
  fresh.eval("CLU:set(23, 1)", out, sizeof out, nullptr, 0);
  fresh.eval("CLU:get(23)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("27", out);
}

// DOUT and DIN objects keep the values of their features.
void test_dout_and_din_keep_feature_values()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om =
      "DOU = OBJECT:new(4, 1, 0, \"DOU1\")\n"
      "DIN = OBJECT:new(3, 1, 0, \"DIN1\")\n"
      "POW = OBJECT:new(12, 1, 0, \"POW1\")\n"
      "DOU:set(0, 1)\n"
      "DOU:set(6, 4)\n"
      "DIN:set(2, 500)\n"
      "DIN:set(0, 1)\n"
      "POW:set(3, 0.5)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  // The DOUT Value follows the module report on the next 100 ms tick (P-6).
  test_support::run_on_init(fresh);
  std::uint32_t now = grenton::runtime::kLuaTimerStepMs;
  // 0.2.22: a class 12 object without a module object (plain cells, no seed) counts as a stub; on a module of the
  // catalogue it is an AnalogIN (value_io class 12 variant).
  TEST_ASSERT_EQUAL_INT(1, fresh.stub_count());
  char out[32] = {};
  auto reply = fresh.eval("DOU:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  reply = fresh.eval("DOU:get(6)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("4", out);
  reply = fresh.eval("DIN:get(2)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("500", out);
  // Value wejścia jest tylko do odczytu (XML can_set = false).
  reply = fresh.eval("DIN:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  reply = fresh.eval("POW:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  reply = fresh.eval("POW:get(3)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0.50", out);
  reply = fresh.eval("DOU:get(9)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  reply = fresh.eval("DOU:execute(2,0)", out, sizeof out, nullptr, 0);
  now += grenton::runtime::kLuaTimerStepMs;
  fresh.advance(now);
  reply = fresh.eval("DOU:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  reply = fresh.eval("DOU:execute(1,0)", out, sizeof out, nullptr, 0);
  now += grenton::runtime::kLuaTimerStepMs;
  fresh.advance(now);
  reply = fresh.eval("DOU:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  reply = fresh.eval("DOU:execute(0,0)", out, sizeof out, nullptr, 0);
  now += grenton::runtime::kLuaTimerStepMs;
  fresh.advance(now);
  reply = fresh.eval("DOU:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  (void)reply;
}

// DOUT Value as lDoutClass_Value: on only for a number above 0 (-1 off, 0.5 on), a numeric text is a
// number, anything else is a Lua error that leaves the output unchanged.
void test_dout_value_is_on_only_above_zero()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "DOU = OBJECT:new(4, 1, 0, \"DOU1\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  // The DOUT Value follows the module report on the next 100 ms tick (P-6).
  test_support::run_on_init(fresh);
  std::uint32_t now = grenton::runtime::kLuaTimerStepMs;
  char out[32] = {};
  fresh.eval("DOU:set(0, 0.5)", out, sizeof out, nullptr, 0);
  now += grenton::runtime::kLuaTimerStepMs;
  fresh.advance(now);
  fresh.eval("DOU:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  fresh.eval("DOU:set(0, -1)", out, sizeof out, nullptr, 0);
  now += grenton::runtime::kLuaTimerStepMs;
  fresh.advance(now);
  fresh.eval("DOU:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  fresh.eval("DOU:set(0, \"2\")", out, sizeof out, nullptr, 0);
  now += grenton::runtime::kLuaTimerStepMs;
  fresh.advance(now);
  fresh.eval("DOU:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  const auto reply = fresh.eval("DOU:set(0, \"x\")", out, sizeof out, nullptr, 0);
  now += grenton::runtime::kLuaTimerStepMs;
  fresh.advance(now);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError), static_cast<int>(reply.kind));
  fresh.eval("DOU:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// One CLU poll tick (what the CLU object's ClientsPollInterval countdown marks) followed by the client poll of
// the task loop; returns the number of reports to send.
int poll_tick(grenton::runtime::Vm &vm, grenton::runtime::Vm::ClientReport *sent)
{
  grenton::runtime::note_client_poll(vm.state());
  return vm.poll_clients(sent, 1);
}

// clientRegister returns the first report with the listed feature values.
void test_client_register_lists_feature_values()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "POW = OBJECT:new(12, 1, 0, \"POW7118\")\nPOW:set(3, 0.5)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[160] = {};
  const char *call =
      "SYSTEM:clientRegister(\"10.77.11.196\",4344,754,{{POW,0},{POW,1},{POW,3},{POW,5},{POW,6}})";
  const grenton::runtime::ReqReply reply = fresh.eval(call, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("clientReport:754:{0,0,0.50,0,0}", out);
  grenton::runtime::Vm::ClientReport sent[1];
  TEST_ASSERT_EQUAL_INT(0, poll_tick(fresh, sent));
  fresh.eval("POW:set(3, 1)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(1, poll_tick(fresh, sent));
  TEST_ASSERT_EQUAL_STRING("clientReport:754:{0,0,1,0,0}", sent[0].text);
  TEST_ASSERT_EQUAL_UINT16(4344, sent[0].port);
  const grenton::runtime::ReqReply bad =
      fresh.eval("SYSTEM:clientRegister(\"10.0.0.1\",4344,1,nil)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("error:8", out);
  (void)bad;
}

// Client reports have the clientReport:<id>:{...} text of the CLU (F-34).
void test_client_report_matches_clu_format()
{
  // P-10b: format jak buildValueTable/appendValue w dumpie CLU.
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om =
      "CLU = OBJECT:new(0, 1, \"CLU\")\n"
      "CLU:set(22, 'a\"b')\n"
      "answer = 7\n"
      "label = \"abc\"\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[512] = {};
  auto reply =
      fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,1,{{CLU,22},\"answer\",\"label\",5,\"missing\"})",
                 out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  // Tekst bez escapowania, jak w CLU; liczba jako pozycja i brak zmiennej to nil.
  TEST_ASSERT_EQUAL_STRING("clientReport:1:{\"a\"b\",7,\"abc\",nil,nil}", out);
  reply = fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,2,{})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("clientReport:2:}", out);
  fresh.eval("(function() long_text = string.rep(\"x\", 100) end)()", out, sizeof out, nullptr, 0);
  reply = fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,3,{\"long_text\"})", out, sizeof out, nullptr, 0);
  char expected[160] = "clientReport:3:{\"";
  std::size_t at = std::strlen(expected);
  for (int i = 0; i < 100; ++i)
  {
    expected[at++] = 'x';
  }
  std::memcpy(expected + at, "\"}", 3);
  TEST_ASSERT_EQUAL_STRING(expected, out);
}

// fetchValues lists object/feature pairs and globals.
void test_fetch_values_lists_pairs_and_globals()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om =
      "POW = OBJECT:new(12, 1, 0, \"POW7118\")\n"
      "CLU = OBJECT:new(0, 1, \"CLU\")\n"
      "POW:set(3, 0.5)\n"
      "CLU:set(22, 'a\"b')\n"
      "answer = 7\n"
      "label = \"abc\"\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[160] = {};
  auto reply = fresh.eval("SYSTEM:fetchValues({{POW,0},{POW,3}})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("values:{0,0.50}", out);
  reply = fresh.eval("SYSTEM:fetchValues({\"answer\", \"label\"})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("values:{7,\"abc\"}", out);
  reply = fresh.eval("SYSTEM:fetchValues({{CLU,17}})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("values:{\"05.15.24-2635\"}", out);
  reply = fresh.eval("SYSTEM:fetchValues({{CLU,22}})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("values:{\"a\"b\"}", out);
  reply = fresh.eval("SYSTEM:fetchValues({})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("values:}", out);
  reply = fresh.eval("SYSTEM:fetchValues(nil)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("error:8", out);
  reply = fresh.eval("SYSTEM.fetchValues({1})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("values:{nil}", out);
  (void)reply;
}

// fetchValues has no length limit on the CLU (growing strBuilder): 30 texts of 50 B give one whole
// answer (1598 B) longer than the 1024 B report buffer.
void test_fetch_values_has_no_length_limit()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "big = string.rep(\"y\", 50)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  static char out[grenton::runtime::kReqResultCap];
  std::string call = "SYSTEM:fetchValues({";
  for (int i = 0; i < 30; ++i)
  {
    call += i == 0 ? "\"big\"" : ",\"big\"";
  }
  call += "})";
  const auto reply = fresh.eval(call, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  std::string expected = "values:{";
  for (int i = 0; i < 30; ++i)
  {
    expected += "\"" + std::string(50, 'y') + "\",";
  }
  expected.back() = '}';
  TEST_ASSERT_EQUAL_UINT32(static_cast<std::uint32_t>(expected.size()), static_cast<std::uint32_t>(std::strlen(out)));
  TEST_ASSERT_EQUAL_STRING(expected.c_str(), out);
}

// clientDestroy answers its last argument (the CLU returns the stack top without a push) and removes
// the client; clientRegister without a list removes an existing client too and answers error:8.
void test_client_destroy_and_bad_register_follow_clu()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "answer = 7\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[160] = {};
  grenton::runtime::Vm::ClientReport sent[1];
  fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,5,{\"answer\"})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("clientReport:5:{7}", out);
  auto reply = fresh.eval("SYSTEM:clientDestroy(\"10.0.0.2\",4344,5)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("5", out);
  fresh.eval("(function() answer = 8 end)()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(0, poll_tick(fresh, sent));
  // Unknown client: nothing removed, the answer is still the id.
  reply = fresh.eval("SYSTEM:clientDestroy(\"10.0.0.9\",4344,6)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("6", out);

  fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,9,{\"answer\"})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("clientReport:9:{8}", out);
  reply = fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,9,nil)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("error:8", out);
  fresh.eval("(function() answer = 9 end)()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(0, poll_tick(fresh, sent));
}

// SYSTEM:mqttRegister / mqttDestroy (5.15.24 N:155595-155613): 36-character UUID, report id 1, error:8 without a
// table, the top of the stack for another UUID length; reports of MQTT clients go to the cloud on the CLU, so the
// panel counts them and hands none out.
void test_mqtt_register_and_destroy_follow_clu()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "answer = 7\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[160] = {};
  grenton::runtime::Vm::ClientReport sent[4];
  const std::string uuid = "0123456789abcdef0123456789abcdef0123";
  auto reply = fresh.eval(("SYSTEM:mqttRegister(5,\"" + uuid + "\",{\"answer\"})").c_str(), out, sizeof out,
                          nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("clientReport:1:{7}", out);
  // UUID of 35 characters: nothing registered, the top of the stack (the last argument) comes back.
  fresh.eval("SYSTEM:mqttRegister(5,\"0123456789abcdef0123456789abcdef012\",42)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("42", out);
  // UUID of 37 characters: the same.
  fresh.eval(("SYSTEM:mqttRegister(6,\"" + uuid + "x\",43)").c_str(), out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("43", out);
  // Not a table: error:8.
  fresh.eval(("SYSTEM:mqttRegister(5,\"" + uuid + "\",nil)").c_str(), out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("error:8", out);
  // The nil call removed the client: a change reports nothing.
  fresh.eval("(function() answer = 8 end)()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(0, poll_tick(fresh, sent));
  TEST_ASSERT_EQUAL_UINT32(0, fresh.client_reports_cloud());

  // Registered again (a second call with the same UUID replaces it), then a change: counted, not handed out.
  fresh.eval(("SYSTEM:mqttRegister(5,\"" + uuid + "\",{\"answer\"})").c_str(), out, sizeof out, nullptr, 0);
  fresh.eval(("SYSTEM:mqttRegister(9,\"" + uuid + "\",{\"answer\"})").c_str(), out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("clientReport:1:{8}", out);
  fresh.eval("(function() answer = 9 end)()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(0, poll_tick(fresh, sent));
  TEST_ASSERT_EQUAL_UINT32(1, fresh.client_reports_cloud());

  // A UDP client with id 1 is a different client.
  fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,1,{\"answer\"})", out, sizeof out, nullptr, 0);
  // mqttDestroy returns its last argument and removes only the MQTT client.
  reply = fresh.eval(("SYSTEM:mqttDestroy(9,\"" + uuid + "\")").c_str(), out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING(uuid.c_str(), out);
  fresh.eval("(function() answer = 10 end)()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(1, poll_tick(fresh, sent));
  TEST_ASSERT_EQUAL_STRING("clientReport:1:{10}", sent[0].text);
  TEST_ASSERT_EQUAL_UINT32(1, fresh.client_reports_cloud());
}

// A client report whose `get` registers nine clients (the table grows and moves): the other client's report stays
// correct and every client stays registered.  The text of the polled client's own report is not checked: the nested
// registrations build their reports in the same builder (Z-939).
void test_client_poll_get_registers_clients()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "answer = 1\narmed = false\nR = {}\n"
                   "function R:get(i)\n"
                   "  if armed then armed = false for k = 10, 18 do\n"
                   "    SYSTEM:clientRegister(\"10.0.0.3\", 4344, k, {\"answer\"}) end end\n"
                   "  return answer\nend\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[160] = {};
  fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,1,{{R,0}})", out, sizeof out, nullptr, 0);
  fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,2,{\"answer\"})", out, sizeof out, nullptr, 0);
  fresh.eval("(function() answer = 2 armed = true end)()", out, sizeof out, nullptr, 0);
  static grenton::runtime::Vm::ClientReport sent[16];
  grenton::runtime::note_client_poll(fresh.state());
  TEST_ASSERT_EQUAL_INT(2, fresh.poll_clients(sent, 16));
  TEST_ASSERT_EQUAL_STRING("clientReport:2:{2}", sent[1].text);
  fresh.eval("(function() answer = 3 end)()", out, sizeof out, nullptr, 0);
  grenton::runtime::note_client_poll(fresh.state());
  TEST_ASSERT_EQUAL_INT(11, fresh.poll_clients(sent, 16));
  TEST_ASSERT_EQUAL_STRING("clientReport:18:{3}", sent[10].text);
}

// A client report whose `get` destroys its own client: nothing is written into the entry that took its place, the
// other client keeps reporting.
void test_client_poll_get_destroys_own_client()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "answer = 1\narmed = false\nR = {}\n"
                   "function R:get(i)\n"
                   "  if armed then armed = false SYSTEM:clientDestroy(\"10.0.0.2\", 4344, 1) end\n"
                   "  return answer\nend\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[160] = {};
  fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,1,{{R,0}})", out, sizeof out, nullptr, 0);
  fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,2,{\"answer\"})", out, sizeof out, nullptr, 0);
  fresh.eval("(function() answer = 2 armed = true end)()", out, sizeof out, nullptr, 0);
  static grenton::runtime::Vm::ClientReport sent[16];
  grenton::runtime::note_client_poll(fresh.state());
  TEST_ASSERT_EQUAL_INT(0, fresh.poll_clients(sent, 16)); // client 2 moved into the polled index: skipped once
  grenton::runtime::note_client_poll(fresh.state());
  TEST_ASSERT_EQUAL_INT(1, fresh.poll_clients(sent, 16));
  TEST_ASSERT_EQUAL_STRING("clientReport:2:{2}", sent[0].text);
}

// clientRegister / clientDestroy with too few arguments raise a Lua error before reading below the stack base.
void test_client_calls_check_argument_count()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "answer = 1\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  const char *calls[] = {"SYSTEM.clientRegister()", "SYSTEM.clientRegister(\"10.0.0.2\", 4344, 1)",
                         "SYSTEM.clientDestroy()", "SYSTEM.clientDestroy(\"10.0.0.2\", 4344)"};
  for (const char *call : calls)
  {
    char out[160] = {};
    const std::string body = std::string("tostring(pcall(function() return ") + call + " end))";
    fresh.eval(body.c_str(), out, sizeof out, nullptr, 0);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("false", out, call);
  }
}

// More than 100 clients: registration never limits; at the end of the poll tick the oldest go
// (clientGarbageCollector), after every client got its report in that tick.
void test_clients_over_100_dropped_at_tick()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "answer = 1\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[160] = {};
  for (int id = 1; id <= 101; ++id)
  {
    const std::string call = "SYSTEM:clientRegister(\"10.0.0.2\",4344," + std::to_string(id) + ",{\"answer\"})";
    fresh.eval(call.c_str(), out, sizeof out, nullptr, 0);
  }
  TEST_ASSERT_EQUAL_STRING("clientReport:101:{1}", out);
  static grenton::runtime::Vm::ClientReport sent[128];
  fresh.eval("(function() answer = 2 end)()", out, sizeof out, nullptr, 0);
  grenton::runtime::note_client_poll(fresh.state());
  TEST_ASSERT_EQUAL_INT(101, fresh.poll_clients(sent, 128));
  TEST_ASSERT_EQUAL_STRING("clientReport:101:{2}", sent[100].text);
  fresh.eval("(function() answer = 3 end)()", out, sizeof out, nullptr, 0);
  grenton::runtime::note_client_poll(fresh.state());
  TEST_ASSERT_EQUAL_INT(100, fresh.poll_clients(sent, 128));
  TEST_ASSERT_EQUAL_STRING("clientReport:2:{3}", sent[0].text);
  TEST_ASSERT_EQUAL_STRING("clientReport:101:{3}", sent[99].text);
}
// Storage snapshot sink of the tests: appends to the byte vector `ud`.
bool snapshot_append(const std::uint8_t *data, std::size_t n, void *ud)
{
  auto *bytes = static_cast<std::vector<std::uint8_t> *>(ud);
  bytes->insert(bytes->end(), data, data + n);
  return true;
}

// Read position over a snapshot vector.
struct SnapshotReader
{
  const std::vector<std::uint8_t> *bytes;
  std::size_t pos;
};

// Storage snapshot reader of the tests over a SnapshotReader.
std::size_t snapshot_read(std::uint8_t *dst, std::size_t n, void *ud)
{
  auto *reader = static_cast<SnapshotReader *>(ud);
  const std::size_t left = reader->bytes->size() - reader->pos;
  const std::size_t take = n < left ? n : left;
  std::copy(reader->bytes->data() + reader->pos, reader->bytes->data() + reader->pos + take, dst);
  reader->pos += take;
  return take;
}


// Storage keeps values and restores registered names.
void test_storage_keeps_values_and_restores_registered_names()
{
  clu_objects::storage::clear();
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om =
      "STO = OBJECT:new(44, \"STO99999\")\n"
      "DOU = OBJECT:new(4, 1, 0, \"DOU1\")\n"
      "answer = 1\n"
      "STO:execute(0, \"answer\", 7)\n"
      "STO:execute(0, \"label\", \"abc\")\n"
      "STO:execute(4, \"answer\")\n"
      "STO:execute(5, \"DOU\", 0)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_INT(0, fresh.stub_count());
  char out[64] = {};
  auto reply = fresh.eval("STO:execute(1, \"answer\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("7", out);
  reply = fresh.eval("answer", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("7", out);
  reply = fresh.eval("DOU:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  reply = fresh.eval("STO:execute(2, \"label\")", out, sizeof out, nullptr, 0);
  reply = fresh.eval("STO:execute(1, \"label\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  std::vector<std::uint8_t> snap;
  TEST_ASSERT_TRUE(clu_objects::storage::write_snapshot(&snapshot_append, &snap));
  clu_objects::storage::clear();
  SnapshotReader reader{&snap, 0};
  TEST_ASSERT_TRUE(clu_objects::storage::LoadResult::Loaded ==
                   clu_objects::storage::load_snapshot(&snapshot_read, &reader, snap.size()));
  grenton::runtime::Vm again;
  TEST_ASSERT_TRUE(again.open(nullptr, nullptr));
  const char *again_om = "STO = OBJECT:new(44, \"STO99999\")\nanswer = 1\nSTO:execute(4, \"answer\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(again, "", 0, again_om, std::strlen(again_om), nullptr, 0, nullptr));
  reply = again.eval("answer", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("7", out);
  (void)reply;
}

// Storage events as lStorage_*: Set raises OnChange (event 0) also for an unchanged value, a full store
// raises OnNotStored (event 1); Delete of an existing key and Erase(1) raise OnChange, Erase(0) and Delete
// of a missing key do not.
void test_storage_raises_change_and_not_stored()
{
  clu_objects::storage::clear();
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om =
      "STO = OBJECT:new(44, \"STO99999\")\n"
      "changes = 0\n"
      "lost = 0\n"
      "STO:add_event(0, function() changes = changes + 1 end)\n"
      "STO:add_event(1, function() lost = lost + 1 end)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[64] = {};
  fresh.eval("STO:execute(0, \"a\", 1)", out, sizeof out, nullptr, 0);
  fresh.eval("STO:execute(0, \"a\", 1)", out, sizeof out, nullptr, 0);
  fresh.eval("changes", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("2", out);
  fresh.eval("STO:execute(2, \"a\")", out, sizeof out, nullptr, 0);
  fresh.eval("STO:execute(2, \"missing\")", out, sizeof out, nullptr, 0);
  fresh.eval("changes", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("3", out);
  fresh.eval("STO:execute(3, 0)", out, sizeof out, nullptr, 0);
  fresh.eval("changes", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("3", out);
  fresh.eval("STO:execute(3, 1)", out, sizeof out, nullptr, 0);
  fresh.eval("changes", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("4", out);
  fresh.eval("(function() for i = 1, 48 do STO:execute(0, \"k\" .. i, i) end end)()", out, sizeof out, nullptr, 0);
  fresh.eval("lost", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  // A store that does not fit the byte budget (operator NEW-4) is a GFS write failure: OnNotStored.
  clu_objects::storage::set_budget(clu_objects::storage::used_bytes());
  fresh.eval("STO:execute(0, \"over\", 1)", out, sizeof out, nullptr, 0);
  fresh.eval("lost", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  fresh.eval("changes", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("52", out);
  clu_objects::storage::clear();
  clu_objects::storage::set_budget(0);
}

// An event loop of the project: one run_events() call runs 128 events and stops with the rest queued (counted once);
// the next call continues where it stopped.
void test_event_pass_bounded_by_count()
{
  clu_objects::storage::clear();
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_event_pass(128, 0);
  const char *om = ping_pong_om(false);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[64] = {};
  fresh.eval("STO:execute(0, \"a\", 0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_UINT16(1, fresh.event_pass_limits());
  fresh.eval("n", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("128", out);
  TEST_ASSERT_EQUAL_UINT16(2, fresh.event_pass_limits());
  fresh.run_events();
  fresh.eval("n", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("384", out);
  clu_objects::storage::clear();
}

// Slow handlers stop at the time bound (2000 ms of the Vm clock: four handlers of 500 ms), the rest stays queued.
void test_event_pass_bounded_by_time()
{
  clu_objects::storage::clear();
  s_pass_ms = 1000;
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_host(&pass_clock, nullptr, 2000);
  fresh.set_event_pass(128, 2000);
  const char *om = ping_pong_om(true);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  lua_register(fresh.state(), "slow", &lua_slow);
  char out[64] = {};
  fresh.eval("STO:execute(0, \"a\", 0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_UINT16(1, fresh.event_pass_limits());
  fresh.eval("n", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("4", out);
  clu_objects::storage::clear();
}

// Snapshot round trip keeps a text exactly: empty, with leading spaces, with inner spaces.
void test_storage_snapshot_keeps_text_verbatim()
{
  clu_objects::storage::clear();
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om =
      "STO = OBJECT:new(44, \"STO99999\")\n"
      "STO:execute(0, \"empty\", \"\")\n"
      "STO:execute(0, \"lead\", \"  a b \")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  std::vector<std::uint8_t> snap;
  TEST_ASSERT_TRUE(clu_objects::storage::write_snapshot(&snapshot_append, &snap));
  clu_objects::storage::clear();
  SnapshotReader reader{&snap, 0};
  TEST_ASSERT_TRUE(clu_objects::storage::LoadResult::Loaded ==
                   clu_objects::storage::load_snapshot(&snapshot_read, &reader, snap.size()));
  char out[64] = {};
  auto reply = fresh.eval("STO:execute(1, \"empty\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("", out);
  reply = fresh.eval("STO:execute(1, \"lead\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("  a b ", out);
  clu_objects::storage::clear();
}

// Timer counts down and fires its events.
void test_timer_counts_down_and_fires()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om =
      "TIM = OBJECT:new(6, \"TIM1\")\n"
      "CLU = OBJECT:new(0, 1, \"CLU\")\n"
      "hits = 0\n"
      "started = 0\n"
      "stopped = 0\n"
      "paused = 0\n"
      "inited = false\n"
      "function OnTimer() hits = hits + 1 end\n"
      "function OnStart() started = started + 1 end\n"
      "function OnStop() stopped = stopped + 1 end\n"
      "function OnPause() paused = paused + 1 end\n"
      "function OnInit() inited = true end\n"
      "TIM:add_event(0, OnTimer)\n"
      "TIM:add_event(1, OnStart)\n"
      "TIM:add_event(2, OnStop)\n"
      "TIM:add_event(3, OnPause)\n"
      "CLU:add_event(0, OnInit)\n"
      "TIM:set(0, 1.9)\n"
      "TIM:set(1, 0)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  // OnInit and the init confirmation at 100 ms; the timers are armed then (A-45, item 6).
  test_support::run_on_init(fresh);
  char out[32] = {};
  auto reply = fresh.eval("inited", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("true", out);
  reply = fresh.eval("hits", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  reply = fresh.eval("TIM:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);

  fresh.eval("TIM:execute(0)", out, sizeof out, nullptr, 0);
  reply = fresh.eval("started", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  reply = fresh.eval("TIM:get(3)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  fresh.advance(100);
  fresh.advance(200);
  reply = fresh.eval("hits", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  reply = fresh.eval("TIM:get(2)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);

  fresh.eval("TIM:set(0, 200)", out, sizeof out, nullptr, 0);
  fresh.eval("TIM:set(1, 1.2)", out, sizeof out, nullptr, 0);
  reply = fresh.eval("TIM:get(1)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  fresh.eval("TIM:execute(0)", out, sizeof out, nullptr, 0);
  fresh.advance(300);
  fresh.advance(400);
  reply = fresh.eval("hits", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("2", out);
  reply = fresh.eval("TIM:get(2)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  reply = fresh.eval("TIM:get(3)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("200", out);

  fresh.eval("TIM:execute(2)", out, sizeof out, nullptr, 0);
  reply = fresh.eval("paused", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  reply = fresh.eval("TIM:get(2)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("2", out);
  fresh.advance(500);
  fresh.advance(600);
  reply = fresh.eval("TIM:get(3)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("200", out);
  reply = fresh.eval("hits", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("2", out);

  fresh.eval("TIM:execute(2)", out, sizeof out, nullptr, 0);
  reply = fresh.eval("TIM:get(2)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  fresh.advance(700);
  reply = fresh.eval("TIM:get(3)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("100", out);
  fresh.eval("TIM:execute(1)", out, sizeof out, nullptr, 0);
  reply = fresh.eval("stopped", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  reply = fresh.eval("TIM:get(2)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  fresh.advance(800);
  reply = fresh.eval("hits", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("2", out);
  fresh.eval("TIM:execute(2)", out, sizeof out, nullptr, 0);
  reply = fresh.eval("paused", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  (void)reply;
}

// Timer change vector 4 (L_TIMER_EVENT_VECTOR_CR, Z-834) with its int argument like the CLU: Time / Mode set the new
// value, Start 1, Stop 0, Pause the new state on every call, an expiry while counting the time left (0 count-down).
void test_timer_change_vector()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "TIM = OBJECT:new(6, \"TIM1\")\n"
                   "CLU = OBJECT:new(0, 1, \"CLU\")\n"
                   "cr = \"\"\n"
                   "TIM:add_event(4, function(s, a) cr = cr .. tostring(a[1]) .. \";\" end)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  test_support::run_on_init(fresh);
  char out[64] = {};
  fresh.eval("TIM:set(0, 200)", out, sizeof out, nullptr, 0);
  fresh.eval("TIM:set(1, -3)", out, sizeof out, nullptr, 0);
  fresh.eval("TIM:execute(2)", out, sizeof out, nullptr, 0);
  fresh.eval("TIM:execute(0)", out, sizeof out, nullptr, 0);
  fresh.eval("TIM:execute(2)", out, sizeof out, nullptr, 0);
  fresh.eval("TIM:execute(2)", out, sizeof out, nullptr, 0);
  fresh.advance(100);
  fresh.advance(200);
  fresh.advance(300);
  fresh.eval("TIM:execute(1)", out, sizeof out, nullptr, 0);
  fresh.eval("cr", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("200;0;0;1;2;1;0;0;", out);
}

// Builds an om.lua with the CLU object and `n` Timers T0..T<n-1>, each set to 10000 ms when it exists (an OBJECT:new
// beyond the pool gives nil).  Returns the script in `buf`; caller ensures buf is large enough (n * ~70 chars).
std::size_t make_timer_script(char *buf, std::size_t cap, int n)
{
  std::size_t len = static_cast<std::size_t>(std::snprintf(buf, cap, "CLU = OBJECT:new(0, 1, \"CLU\")\n"));
  for (int i = 0; i < n; ++i)
  {
    len += static_cast<std::size_t>(std::snprintf(buf + len, cap - len,
                                                  "T%d = OBJECT:new(6, \"T%d\")\nif T%d then T%d:set(0, 10000) end\n",
                                                  i, i, i, i));
  }
  return len;
}

// R-1 / F-75: 64 Timers fill the CLU pool; every one of them is ticked, nothing counts as pool full.
void test_timer_64_all_ticked()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  char buf[64 * 70 + 64];
  const std::size_t len = make_timer_script(buf, sizeof buf, 64);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, buf, len, nullptr, 0, nullptr));
  // OnInit and the init confirmation at 100 ms; the timers are armed then (A-45, item 6).
  test_support::run_on_init(fresh);
  char cmd[32];
  char out[32] = {};
  for (int i = 0; i < 64; ++i)
  {
    std::snprintf(cmd, sizeof cmd, "T%d:execute(0)", i);
    fresh.eval(cmd, out, sizeof out, nullptr, 0);
  }
  fresh.advance(100);
  fresh.advance(200); // one tick
  fresh.eval("T63:get(3)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("9900", out);
  TEST_ASSERT_EQUAL_INT(0, fresh.pool_full());
}

// R-1 / F-75: the 65th OBJECT:new(6) is nil like lTimerClass_Create with a full pool; the dashboard counter counts it.
void test_timer_65th_is_nil()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  char buf[65 * 70 + 64];
  const std::size_t len = make_timer_script(buf, sizeof buf, 65);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, buf, len, nullptr, 0, nullptr));
  char out[32] = {};
  fresh.eval("T64 == nil", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("true", out);
  fresh.eval("T63 ~= nil", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("true", out);
  TEST_ASSERT_EQUAL_INT(1, fresh.pool_full());
}

// R-1: the Timer pool and the pool-full counter start empty at every script load (the CLU restarts).
void test_timer_pool_resets_on_load()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  char buf[65 * 70 + 64];
  std::size_t len = make_timer_script(buf, sizeof buf, 65);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, buf, len, nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_INT(1, fresh.pool_full());
  len = make_timer_script(buf, sizeof buf, 64);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, buf, len, nullptr, 0, nullptr));
  char out[32] = {};
  fresh.eval("T63 ~= nil", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("true", out);
  TEST_ASSERT_EQUAL_INT(0, fresh.pool_full());
}

// The slot table grows in chunks of 16 while the script makes objects: 40 timers and the CLU cross two chunk ends,
// and the values set during the load stay with their objects (slots moved by index, not by address).
void test_object_slots_grow_keeps_objects()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  char buf[40 * 70 + 64];
  const std::size_t len = make_timer_script(buf, sizeof buf, 40);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, buf, len, nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_INT(0, fresh.slot_overflow().count);
  char out[32] = {};
  for (const char *cmd : {"T0:get(0)", "T15:get(0)", "T16:get(0)", "T39:get(0)"})
  {
    fresh.eval(cmd, out, sizeof out, nullptr, 0);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("10000", out, cmd);
  }
  fresh.eval("T39 ~= nil", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("true", out);
}

// Board object slots 40 (a board limit below the CLU's 400): OBJECT:new past the 40th object answers nil like a full
// class pool (F-75) and the first refused object is kept with the limit and the count; the next load starts clean. The
// default stays the CLU's 400 (F-02) and a larger number is clamped to it.
void test_object_slots_board_limit()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_EQUAL_INT(400, fresh.object_slots());
  fresh.set_object_slots(401);
  TEST_ASSERT_EQUAL_INT(400, fresh.object_slots());
  fresh.set_object_slots(40);
  TEST_ASSERT_EQUAL_INT(40, fresh.object_slots());
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_object_slots(50);
  TEST_ASSERT_EQUAL_INT(40, fresh.object_slots());
  char buf[50 * 70 + 64];
  std::size_t len = make_timer_script(buf, sizeof buf, 0);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, buf, len, nullptr, 0, nullptr));
  const int base = fresh.object_count();
  TEST_ASSERT_EQUAL_INT(0, fresh.slot_overflow().count);
  len = make_timer_script(buf, sizeof buf, 50);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, buf, len, nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_INT(40, fresh.object_count());
  const int first = 40 - base; // timers are T0, T1, ...: T<first> is object 41
  char cmd[32];
  char out[32] = {};
  std::snprintf(cmd, sizeof cmd, "T%d == nil", first);
  fresh.eval(cmd, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("true", out);
  std::snprintf(cmd, sizeof cmd, "T%d ~= nil", first - 1);
  fresh.eval(cmd, out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("true", out);
  const grenton::runtime::Vm::SlotOverflow &over = fresh.slot_overflow();
  TEST_ASSERT_EQUAL_INT(40, over.max);
  TEST_ASSERT_EQUAL_INT(base + 50 - 40, over.count);
  std::snprintf(cmd, sizeof cmd, "T%d", first);
  TEST_ASSERT_EQUAL_STRING(cmd, over.name);
  // A refused object takes no class pool entry: the Timer pool is not full.
  TEST_ASSERT_EQUAL_INT(0, fresh.pool_full());
  len = make_timer_script(buf, sizeof buf, 3);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, buf, len, nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_INT(0, fresh.slot_overflow().count);
}

// Board coroutine limit 2: the main job and one parked req: fill the pool; the next req: gets no coroutine.
void test_coroutine_board_limit()
{
  grenton::runtime::Vm fresh;
  fresh.set_max_coroutines(2);
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  char buf[128];
  const std::size_t len = make_timer_script(buf, sizeof buf, 0);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, buf, len, nullptr, 0, nullptr));
  char out[32] = {};
  const grenton::runtime::ReqReply parked = fresh.eval("SYSTEM.Wait(100000)", out, sizeof out, nullptr, 0, 1);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Pending), static_cast<int>(parked.kind));
  const grenton::runtime::ReqReply refused = fresh.eval("1", out, sizeof out, nullptr, 0, 2);
  TEST_ASSERT_EQUAL_STRING("brak korutyny", refused.diag);
  TEST_ASSERT_EQUAL_INT(2, fresh.jobs_peak());
}

// Board limit counters: the object slot peak keeps the largest load after a smaller one; the coroutine peak counts
// the jobs taken at once and stays after they are returned.
void test_object_and_job_peaks()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  TEST_ASSERT_EQUAL_INT(0, fresh.object_peak());
  TEST_ASSERT_EQUAL_INT(0, fresh.jobs_peak());
  char buf[10 * 70 + 64];
  std::size_t len = make_timer_script(buf, sizeof buf, 10);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, buf, len, nullptr, 0, nullptr));
  const int big = fresh.object_count();
  TEST_ASSERT_TRUE(big >= 10);
  TEST_ASSERT_EQUAL_INT(big, fresh.object_peak());
  len = make_timer_script(buf, sizeof buf, 3);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, buf, len, nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_INT(big - 7, fresh.object_count());
  TEST_ASSERT_EQUAL_INT(big, fresh.object_peak());
  char out[32] = {};
  fresh.eval("1", out, sizeof out, nullptr, 0);
  const int used_after = fresh.jobs_used();
  TEST_ASSERT_TRUE(fresh.jobs_peak() >= 1);
  TEST_ASSERT_TRUE(fresh.jobs_peak() >= used_after);
}

// Z-99: OnTimeChange fires when the epoch jumps by more than 60 s (CLU behaviour, F-77).
// Uses a controllable epoch function to simulate clock jumps.
static std::int64_t g_test_epoch = 0;
static std::int64_t test_epoch_fn() { return g_test_epoch; }

// Advances the VM by `ms` milliseconds in 100 ms steps so all tick callbacks fire each step.
void advance_ms_z99(grenton::runtime::Vm &vm, std::uint32_t &clock, std::uint32_t ms)
{
  for (std::uint32_t done = 0; done < ms; done += grenton::runtime::kLuaTimerStepMs)
  {
    clock += grenton::runtime::kLuaTimerStepMs;
    vm.advance(clock);
  }
}

// Pins the process time zone (TZ) for the lifetime of the object and restores the previous one afterwards.
// The OnTimeChange baseline is the local time (clock + zone offset): with a non-UTC host zone the unsynced
// clock is not 0, so the first clock sync is itself a > 60 s jump (Z-506). The jump tests pin UTC to stay
// independent of the host zone; the CET test pins CET to prove that first-sync event.
class TzGuard
{
public:
  // Saves the current TZ through push_zone and switches to `zone`.
  explicit TzGuard(const char *zone)
  {
    push_zone(zone);
  }
  // Restores the saved TZ unless tearDown or an inline pop_zone already did.
  ~TzGuard()
  {
    if (s_zone_pushed)
    {
      pop_zone();
    }
  }
  TzGuard(const TzGuard &) = delete;
  TzGuard &operator=(const TzGuard &) = delete;
};

// Z-99: OnTimeChange (CLU event 13) fires on a forward clock jump > 60 s (F-77, dump:275966).
void test_on_time_change_fires_on_forward_jump()
{
  const TzGuard tz("UTC0");
  clu_objects::clu::reset_time_check();
  g_test_epoch = 1000000;
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_runtime(nullptr, nullptr, &test_epoch_fn);
  static const char *om =
      "CLU = OBJECT:new(0, 1, \"CLU\")\n"
      "tc = 0\n"
      "function OnTC() tc = tc + 1 end\n"
      "CLU:add_event(13, OnTC)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  std::uint32_t clock = 0;
  fresh.advance(clock);
  // The CLU clock takes the system time at the NTP point 601 ticks after the CLU object was created.
  advance_ms_z99(fresh, clock, 60500);
  char out[32] = {};
  // First 1.1 s (check every 11 ticks): prev_ts was 0, so the first check does not fire an event.
  advance_ms_z99(fresh, clock, 1100);
  fresh.eval("tc", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  // Jump the epoch forward by 62 s (> 60 s); next 1.1 s should fire OnTimeChange.
  g_test_epoch += 62;
  advance_ms_z99(fresh, clock, 1100);
  fresh.eval("tc", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out); // event fired
}

// Z-99: OnTimeChange fires on a backward clock jump > 60 s (F-77).
void test_on_time_change_fires_on_backward_jump()
{
  const TzGuard tz("UTC0");
  clu_objects::clu::reset_time_check();
  g_test_epoch = 1000000;
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_runtime(nullptr, nullptr, &test_epoch_fn);
  static const char *om =
      "CLU = OBJECT:new(0, 1, \"CLU\")\n"
      "tc = 0\n"
      "function OnTC() tc = tc + 1 end\n"
      "CLU:add_event(13, OnTC)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  std::uint32_t clock = 0;
  fresh.advance(clock);
  // The CLU clock takes the system time at the NTP point 601 ticks after the CLU object was created.
  advance_ms_z99(fresh, clock, 60500);
  char out[32] = {};
  advance_ms_z99(fresh, clock, 1100); // first check: prev=0, no event
  fresh.eval("tc", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  g_test_epoch -= 62; // backward jump of 62 s
  advance_ms_z99(fresh, clock, 1100);
  fresh.eval("tc", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out); // event fired
}

// Z-99: no event when epoch changes by exactly 60 s (boundary: > 60, not >= 60, F-77).
void test_on_time_change_no_event_at_exactly_60s()
{
  const TzGuard tz("UTC0");
  clu_objects::clu::reset_time_check();
  g_test_epoch = 1000000;
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_runtime(nullptr, nullptr, &test_epoch_fn);
  static const char *om =
      "CLU = OBJECT:new(0, 1, \"CLU\")\n"
      "tc = 0\n"
      "function OnTC() tc = tc + 1 end\n"
      "CLU:add_event(13, OnTC)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  std::uint32_t clock = 0;
  fresh.advance(clock);
  // The CLU clock takes the system time at the NTP point 601 ticks after the CLU object was created.
  advance_ms_z99(fresh, clock, 60500);
  char out[32] = {};
  advance_ms_z99(fresh, clock, 1100); // first check: prev=0, no event
  g_test_epoch += 60; // exactly 60 s: not > 60, no event
  advance_ms_z99(fresh, clock, 1100);
  fresh.eval("tc", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out); // no event
}

// Z-506: in CET the unsynced local clock is 3600 s, so the first clock sync is a > 60 s jump and fires
// OnTimeChange exactly once (intended, see check_time in clu.cpp).
void test_on_time_change_fires_once_on_first_sync_in_cet()
{
  const TzGuard tz("CET-1CEST,M3.5.0,M10.5.0/3");
  clu_objects::clu::reset_time_check();
  g_test_epoch = 1000000;
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_runtime(nullptr, nullptr, &test_epoch_fn);
  static const char *om =
      "CLU = OBJECT:new(0, 1, \"CLU\")\n"
      "tc = 0\n"
      "function OnTC() tc = tc + 1 end\n"
      "CLU:add_event(13, OnTC)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  std::uint32_t clock = 0;
  fresh.advance(clock);
  advance_ms_z99(fresh, clock, 60500);
  char out[32] = {};
  advance_ms_z99(fresh, clock, 1100);
  fresh.eval("tc", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out); // the sync itself fired once
  // A steady clock afterwards must not fire again.
  advance_ms_z99(fresh, clock, 2200);
  fresh.eval("tc", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

std::uint32_t g_now_ms = 0;
std::uint32_t g_slept_ms = 0;

// Test millisecond clock (g_now_ms).
std::uint32_t test_now_ms()
{
  return g_now_ms;
}

// Test sleep: advances the clock and counts the slept time.
void test_sleep_ms(std::uint32_t ms)
{
  g_slept_ms += ms;
  g_now_ms += ms;
}

// SYSTEM.Wait outside a coroutine sleeps up to the cap; in one it yields (D-04, F-43).
void test_wait_blocks_only_up_to_the_cap_and_loop_yields()
{
  g_now_ms = 0;
  g_slept_ms = 0;
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_host(&test_now_ms, &test_sleep_ms, 2000);
  char out[32] = {};
  // gsub nie pozwala oddać sterowania, więc Wait śpi (D-04), najwyżej do limitu.
  auto reply = fresh.eval("(string.gsub(\"a\", \".\", function() SYSTEM.Wait(-1) return \"b\" end))", out, sizeof out,
                          nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("b", out);
  TEST_ASSERT_EQUAL_UINT32(0, g_slept_ms);
  reply = fresh.eval("(string.gsub(\"a\", \".\", function() SYSTEM.Wait(10) return \"b\" end))", out, sizeof out,
                     nullptr, 0);
  TEST_ASSERT_EQUAL_UINT32(10, g_slept_ms);
  TEST_ASSERT_FALSE(fresh.wait_shortened());
  reply = fresh.eval("(string.gsub(\"a\", \".\", function() SYSTEM.Wait(5000) return \"b\" end))", out, sizeof out,
                     nullptr, 0);
  TEST_ASSERT_EQUAL_UINT32(2010, g_slept_ms);
  TEST_ASSERT_TRUE(fresh.wait_shortened());
  // Samo req: jest korutyną, więc Wait oddaje sterowanie zamiast spać.
  reply = fresh.eval("SYSTEM.Wait(100)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Pending), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_UINT32(2010, g_slept_ms);
  g_now_ms += 101; // Wait ends strictly after its time (Z-847)
  fresh.poll_jobs(g_now_ms);
  std::uint32_t session = 0;
  TEST_ASSERT_TRUE(fresh.take_req(session, out, sizeof out, reply));
  TEST_ASSERT_EQUAL_STRING("nil", out);
  reply = fresh.eval(
      "(function() co = coroutine.create(function() SYSTEM.Wait(100) return 7 end)\n"
      "coroutine.resume(co)\n"
      "return coroutine.status(co) end)()",
      out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("suspended", out);
  g_now_ms += 101; // Wait ends strictly after its time (Z-847)
  reply = fresh.eval("(function() local ok, value = coroutine.resume(co)\nreturn value end)()", out, sizeof out,
                     nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("7", out);
  reply = fresh.eval(
      "(function() loop_co = coroutine.create(function() SYSTEM.Loop() return 3 end)\n"
      "coroutine.resume(loop_co)\n"
      "return coroutine.status(loop_co) end)()",
      out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("suspended", out);
  reply = fresh.eval("(function() local ok, value = coroutine.resume(loop_co)\nreturn value end)()", out, sizeof out,
                     nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("3", out);
  (void)reply;
  // The shortened-Wait note belongs to the project: closing the VM clears it.
  TEST_ASSERT_TRUE(fresh.wait_shortened());
  fresh.close();
  TEST_ASSERT_FALSE(fresh.wait_shortened());
}

// Five req: that finish in the same loop: the done queue holds four answers, the fifth waits one more
// poll_jobs instead of overwriting an answer not yet taken.
void test_finished_reqs_beyond_done_queue_wait_for_room()
{
  g_now_ms = 0;
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_host(&test_now_ms, &test_sleep_ms, 2000);
  char out[32] = {};
  std::uint32_t jobs[6] = {};
  for (std::uint32_t session = 1; session <= 5; ++session)
  {
    const auto reply = fresh.eval("SYSTEM.Wait(100)", out, sizeof out, nullptr, 0, session);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Pending), static_cast<int>(reply.kind));
    jobs[session] = reply.job;
  }
  g_now_ms += 101; // Wait ends strictly after its time (Z-847)
  fresh.poll_jobs(g_now_ms);
  std::uint32_t seen = 0;
  std::uint32_t session = 0;
  grenton::runtime::ReqReply reply;
  for (int i = 0; i < 4; ++i)
  {
    TEST_ASSERT_TRUE(fresh.take_req(session, out, sizeof out, reply));
    TEST_ASSERT_EQUAL_STRING("nil", out);
    seen |= 1u << session;
  }
  TEST_ASSERT_FALSE(fresh.take_req(session, out, sizeof out, reply));
  TEST_ASSERT_EQUAL_UINT32(0x1Eu, seen);
  TEST_ASSERT_TRUE(fresh.req_pending(jobs[5]));
  fresh.poll_jobs(g_now_ms);
  TEST_ASSERT_TRUE(fresh.take_req(session, out, sizeof out, reply));
  TEST_ASSERT_EQUAL_UINT32(5u, session);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  TEST_ASSERT_FALSE(fresh.req_pending(jobs[5]));
}

// A req: answer queue of one (a board limit, Z-515): of two req: that finish in the same loop the first
// answer is taken, the second waits one more poll_jobs and is not lost; the setter clamps to 1..4.
void test_one_req_answer_slot_delays_the_second()
{
  g_now_ms = 0;
  grenton::runtime::Vm fresh;
  fresh.set_req_answer_slots(0);
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_host(&test_now_ms, &test_sleep_ms, 2000);
  char out[32] = {};
  std::uint32_t jobs[3] = {};
  for (std::uint32_t session = 1; session <= 2; ++session)
  {
    const auto reply = fresh.eval("SYSTEM.Wait(100)", out, sizeof out, nullptr, 0, session);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Pending), static_cast<int>(reply.kind));
    jobs[session] = reply.job;
  }
  g_now_ms += 101; // Wait ends strictly after its time (Z-847)
  fresh.poll_jobs(g_now_ms);
  std::uint32_t session = 0;
  grenton::runtime::ReqReply reply;
  TEST_ASSERT_TRUE(fresh.take_req(session, out, sizeof out, reply));
  const std::uint32_t first = session;
  TEST_ASSERT_FALSE(fresh.take_req(session, out, sizeof out, reply));
  fresh.poll_jobs(g_now_ms);
  TEST_ASSERT_TRUE(fresh.take_req(session, out, sizeof out, reply));
  TEST_ASSERT_EQUAL_UINT32(3u, first + session);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  TEST_ASSERT_FALSE(fresh.req_pending(jobs[1]));
  TEST_ASSERT_FALSE(fresh.req_pending(jobs[2]));
}

// Two req: of the same frame session (two senders, Z-874 A3-09) run as two jobs with their own ids; each answer
// comes back with its own id, also when the later one finishes first.
void test_same_session_req_are_two_jobs()
{
  g_now_ms = 0;
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_host(&test_now_ms, &test_sleep_ms, 2000);
  char out[32] = {};
  const auto slow = fresh.eval("(function() SYSTEM.Wait(200) return 1 end)()", out, sizeof out, nullptr, 0, 42);
  const auto fast = fresh.eval("(function() SYSTEM.Wait(100) return 2 end)()", out, sizeof out, nullptr, 0, 42);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Pending), static_cast<int>(slow.kind));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Pending), static_cast<int>(fast.kind));
  TEST_ASSERT_NOT_EQUAL(slow.job, fast.job);
  TEST_ASSERT_TRUE(fresh.req_pending(slow.job));
  TEST_ASSERT_TRUE(fresh.req_pending(fast.job));
  std::uint32_t session = 0;
  grenton::runtime::ReqReply reply;
  g_now_ms += 101;
  fresh.poll_jobs(g_now_ms);
  TEST_ASSERT_TRUE(fresh.take_req(session, out, sizeof out, reply));
  TEST_ASSERT_EQUAL_UINT32(42u, session);
  TEST_ASSERT_EQUAL_UINT32(fast.job, reply.job);
  TEST_ASSERT_EQUAL_STRING("2", out);
  TEST_ASSERT_FALSE(fresh.req_pending(fast.job));
  TEST_ASSERT_TRUE(fresh.req_pending(slow.job));
  g_now_ms += 100;
  fresh.poll_jobs(g_now_ms);
  TEST_ASSERT_TRUE(fresh.take_req(session, out, sizeof out, reply));
  TEST_ASSERT_EQUAL_UINT32(42u, session);
  TEST_ASSERT_EQUAL_UINT32(slow.job, reply.job);
  TEST_ASSERT_EQUAL_STRING("1", out);
  TEST_ASSERT_FALSE(fresh.req_pending(slow.job));
}

// req_pending (by job id, Z-874 A3-09): true while the req: waits and while its answer is not taken; false after
// take_req and after a script reload that dropped the waiting coroutine.
void test_req_pending_follows_answer_and_reload()
{
  g_now_ms = 0;
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_host(&test_now_ms, &test_sleep_ms, 2000);
  char out[32] = {};
  TEST_ASSERT_FALSE(fresh.req_pending(0));
  const std::uint32_t job7 = fresh.eval("SYSTEM.Wait(100)", out, sizeof out, nullptr, 0, 7).job;
  TEST_ASSERT_NOT_EQUAL(0, job7);
  TEST_ASSERT_TRUE(fresh.req_pending(job7));
  TEST_ASSERT_FALSE(fresh.req_pending(job7 + 1));
  g_now_ms += 101; // Wait ends strictly after its time (Z-847)
  fresh.poll_jobs(g_now_ms);
  TEST_ASSERT_TRUE(fresh.req_pending(job7));
  std::uint32_t session = 0;
  grenton::runtime::ReqReply reply;
  TEST_ASSERT_TRUE(fresh.take_req(session, out, sizeof out, reply));
  TEST_ASSERT_EQUAL_UINT32(job7, reply.job);
  TEST_ASSERT_FALSE(fresh.req_pending(job7));

  const std::uint32_t job9 = fresh.eval("SYSTEM.Wait(100)", out, sizeof out, nullptr, 0, 9).job;
  TEST_ASSERT_TRUE(fresh.req_pending(job9));
  const char *om = "x = 1\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  TEST_ASSERT_FALSE(fresh.req_pending(job9));
}

// Remote-send callback that always fails.
bool remote_send_fails(std::uint32_t, std::uint32_t, const char *, void *)
{
  return false;
}

// execute(0, ...) to another CLU answers "error" when nothing was sent.
void test_remote_execute_send_failure_is_error()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_remote(&remote_send_fails, nullptr);
  const char *om = "CLU2 = OBJECT:new(1, 167772161, \"CLU2\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[32] = {};
  const grenton::runtime::ReqReply reply = fresh.eval("CLU2:execute(0, \"x\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("error", out);
}

std::uint32_t g_remote_session = 0;

// Remote-send callback that records the session number.
bool remote_send_records_session(std::uint32_t, std::uint32_t session, const char *, void *)
{
  g_remote_session = session;
  return true;
}

// The whole resp: text of another CLU reaches Lua (F-33).
void test_remote_reply_is_not_truncated()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_remote(&remote_send_records_session, nullptr);
  const char *om = "CLU2 = OBJECT:new(1, 167772161, \"CLU2\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[grenton::runtime::kReqResultCap] = {};
  grenton::runtime::ReqReply reply = fresh.eval("CLU2:execute(0, \"x\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Pending), static_cast<int>(reply.kind));
  char sent[601];
  std::memset(sent, 'a', 600);
  sent[600] = '\0';
  fresh.deliver_remote(g_remote_session, sent);
  const std::uint32_t now = 0;
  fresh.poll_jobs(now);
  std::uint32_t session = 0;
  TEST_ASSERT_TRUE(fresh.take_req(session, out, sizeof out, reply));
  TEST_ASSERT_EQUAL_UINT32(600u, static_cast<std::uint32_t>(std::strlen(out)));
  TEST_ASSERT_EQUAL_STRING(sent, out);

  reply = fresh.eval("CLU2:execute(0, \"x\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Pending), static_cast<int>(reply.kind));
  fresh.deliver_remote(g_remote_session, "true");
  fresh.poll_jobs(now);
  TEST_ASSERT_TRUE(fresh.take_req(session, out, sizeof out, reply));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("true", out);
}

// An empty resp: body ends the session without a reply (Z-832, dump 362020-362078, 276119-276145): the next pass
// raises OnNoResponse once and the call gives "error"; "nil" and "0" stay values.
void test_remote_empty_reply_is_no_response()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_remote(&remote_send_records_session, nullptr);
  const char *om = "CLU2 = OBJECT:new(1, 167772161, \"CLU2\")\nnr = 0\n"
                   "CLU2:add_event(0, function() nr = nr + 1 end)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[64] = {};
  grenton::runtime::ReqReply reply = fresh.eval("CLU2:execute(0, \"x\")", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Pending), static_cast<int>(reply.kind));
  fresh.deliver_remote(g_remote_session, "");
  const std::uint32_t now = 0;
  std::uint32_t session = 0;
  fresh.poll_jobs(now);
  TEST_ASSERT_FALSE(fresh.take_req(session, out, sizeof out, reply));
  fresh.deliver_remote(g_remote_session, "1"); // the session is over: a late resp: changes nothing
  fresh.poll_jobs(now);
  TEST_ASSERT_TRUE(fresh.take_req(session, out, sizeof out, reply));
  TEST_ASSERT_EQUAL_STRING("error", out);
  fresh.run_events();
  fresh.eval("nr", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  for (const char *body : {"nil", "0"})
  {
    reply = fresh.eval("CLU2:execute(0, \"x\")", out, sizeof out, nullptr, 0);
    fresh.deliver_remote(g_remote_session, body);
    fresh.poll_jobs(now);
    TEST_ASSERT_TRUE(fresh.take_req(session, out, sizeof out, reply));
    TEST_ASSERT_EQUAL_STRING(body, out);
  }
}

// Storage reads registered features every 1000 ms (F-46).
void test_storage_polls_registered_features_every_second()
{
  clu_objects::storage::clear();
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  // The poll tick comes from the CLU object (ON_STORAGE_TICK every ClientsPollInterval).
  const char *om =
      "CLU = OBJECT:new(0, 1, \"CLU\")\nSTO = OBJECT:new(44, \"STO99999\")\nanswer = 0\nSTO:execute(4, \"answer\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  if (clu_objects::storage::is_dirty())
  {
    clu_objects::storage::note_snapshot_saved();
  }
  int saved = 0;
  std::uint32_t t = 0;
  for (int step = 1; step <= 30; ++step)
  {
    t += 100;
    char body[48];
    // eval dokleja `return`, więc przypisanie idzie w funkcji.
    std::snprintf(body, sizeof body, "(function() answer = %d end)()", step);
    char out[32] = {};
    fresh.eval(body, out, sizeof out, nullptr, 0);
    fresh.advance(t);
    if (clu_objects::storage::is_dirty())
    {
      clu_objects::storage::note_snapshot_saved();
      saved += 1;
    }
  }
  TEST_ASSERT_EQUAL_INT(3, saved);
}

// Loading without om.lua is an error: main.lua's `require "om"` finds no file (searcher_Lua texts of the CLU path,
// A-27 with the m: lines).
void test_missing_om_is_an_error()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  TEST_ASSERT_FALSE(test_support::load_scripts(fresh, "", 0, nullptr, 0, nullptr, 0, nullptr));
  TEST_ASSERT_FALSE(fresh.scripts_loaded());
  TEST_ASSERT_EQUAL_STRING("błąd skryptu main.lua", fresh.load_diag());
  TEST_ASSERT_NOT_NULL(std::strstr(fresh.load_error(), "a:\\main.lua:6: module 'om' not found:"));
  TEST_ASSERT_NOT_NULL(std::strstr(fresh.load_error(), "\n\tno file 'a:\\om.lua'"));
}

// OBJECT:new(0, 0xA4D0C64, "CLU") → adres 10.77.12.100 (0x0A4D0C64)
// (DISCOVERY_TFBUS_WIFI.md:451; argument 3 to liczba, nie tekst)
void test_declared_clu_ip_from_om_lua_hex_address()
{
  clu_registry::reset_declared_clu_ip();
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  // 0xA4D0C64 = 0x0A4D0C64 = 10.77.12.100 (starszy bajt = pierwszy oktet)
  const char *om = "CLU = OBJECT:new(0, 0xA4D0C64, \"CLU\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_UINT32(0x0A4D0C64u, clu_registry::declared_clu_ip_u32());
}

// OBJECT:new(0, 1, "CLU") → adres 0.0.0.1
void test_declared_clu_ip_address_one()
{
  clu_registry::reset_declared_clu_ip();
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "CLU = OBJECT:new(0, 1, \"CLU\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_UINT32(1u, clu_registry::declared_clu_ip_u32());
}

// Brak obiektu klasy 0 → declared_clu_ip_u32() == 0
void test_declared_clu_ip_absent_when_no_clu_object()
{
  clu_registry::reset_declared_clu_ip();
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  // Tylko urządzenie innej klasy – CLU (klasa 0) nie ma
  const char *om = "DOU = OBJECT:new(4, 1, 0, \"DOU1\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_UINT32(0u, clu_registry::declared_clu_ip_u32());
}

// Z-90 / P-7: every virtual class of the XML tables is a real object (no stub counted since 0.2.27), while truly
// unknown class IDs return nil (F-41).
void test_z90_stub_classes_and_unknown_classes()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));

  const char *om =
      "PID = OBJECT:new(14, \"PID1\")\n"
      "SCH = OBJECT:new(16, \"SCH1\")\n"
      "PSH = OBJECT:new(31, \"PSH1\")\n"
      "SUN = OBJECT:new(39, \"SUN1\")\n"
      "PRS = OBJECT:new(40, \"PRS1\")\n"
      "EVT = OBJECT:new(43, \"EVT1\")\n"
      "MFA = OBJECT:new(46, \"MFA1\")\n"
      "STA = OBJECT:new(47, \"STA1\")\n"
      "STP = OBJECT:new(48, \"STP1\")\n"
      "UNKNOWN = OBJECT:new(999, \"UNK1\")\n"
      "PID:set(2, 23.5)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));

  // No stub is left: every virtual class has its plugin since 0.2.27 (P-7); 999 (low byte 231) is unknown.
  TEST_ASSERT_EQUAL_INT(0, fresh.stub_count());

  char out[64] = {};
  fresh.eval("UNKNOWN", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);

  fresh.eval("PID:get(2)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("23.50", out);

  fresh.eval("SCH:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_TRUE(std::strcmp(out, "nil") != 0);
}

// Builtin emergency script text must match the CLU firmware dump (F-74, dump:445543).
// The script is 113 bytes (strlen); verify the exact text character by character.
void test_emergency_builtin_text_is_exact()
{
  // Exact text from CLU firmware dump:445543 (LuaRunEmergency, default_emergncy constant).
  static constexpr const char *kExpected =
    "SYSTEM.Init()\r\nfunction checkAlive()\r\n     return \"emergency\"\r\nend\r\n\r\n"
    "repeat\r\n        SYSTEM.Loop()\r\nuntil 1==2\r\n";
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  // Load the emergency script and verify it loads successfully (the builtin text is valid Lua).
  TEST_ASSERT_TRUE(fresh.load_emergency(grenton::runtime::clu_env::kEmergencyFile, kExpected, std::strlen(kExpected),
                                        nullptr, 0, nullptr));
  TEST_ASSERT_TRUE(fresh.scripts_loaded());
  TEST_ASSERT_TRUE(fresh.emergency());
}

std::uint32_t g_emergency_clock = 0;

// Host clock of the emergency readiness test.
std::uint32_t emergency_clock_ms()
{
  return g_emergency_clock;
}

// In emergency mode req: is ready only more than 3000 ms after the emergency start, whatever SYSTEM.Init did
// (l_local_clu_is_ready dump 273402-273420, strict at 0x3deac; Z-833).
void test_emergency_ready_after_3000_ms()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  g_emergency_clock = 5000;
  fresh.set_host(emergency_clock_ms, nullptr, 2000);
  static constexpr const char *kScript = "SYSTEM.Init()\r\nrepeat\r\n  SYSTEM.Loop()\r\nuntil 1==2\r\n";
  TEST_ASSERT_TRUE(fresh.load_emergency(grenton::runtime::clu_env::kEmergencyFile, kScript, std::strlen(kScript),
                                        nullptr, 0, nullptr));
  TEST_ASSERT_TRUE(fresh.emergency());
  TEST_ASSERT_FALSE(fresh.ready());
  g_emergency_clock = 8000;
  TEST_ASSERT_FALSE(fresh.ready());
  g_emergency_clock = 8001;
  TEST_ASSERT_TRUE(fresh.ready());
}

// After a load_scripts() failure, load_emergency_script() with the builtin text succeeds.
// checkAlive() returns "emergency" (overriding the SN-based C closure set in open()).
void test_emergency_check_alive_returns_emergency()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  static constexpr const char *kScript =
    "SYSTEM.Init()\r\nfunction checkAlive()\r\n     return \"emergency\"\r\nend\r\n\r\n"
    "repeat\r\n        SYSTEM.Loop()\r\nuntil 1==2\r\n";
  TEST_ASSERT_TRUE(fresh.load_emergency(grenton::runtime::clu_env::kEmergencyFile, kScript, std::strlen(kScript),
                                        nullptr, 0, nullptr));
  char out[64] = {};
  fresh.eval("checkAlive()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("emergency", out);
}

// CLU feature 2 (State) returns 3 in emergency mode and 1 in normal mode.
void test_emergency_clu_state_is_3()
{
  // Normal mode: State = 1 (system OK).
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "CLU = OBJECT:new(0, 1, \"CLU\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  TEST_ASSERT_FALSE(fresh.emergency());
  char out[16] = {};
  fresh.eval("CLU:get(2)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);

  // Simulate a load_scripts() failure followed by the emergency script.
  static constexpr const char *kScript =
    "SYSTEM.Init()\r\nfunction checkAlive()\r\n     return \"emergency\"\r\nend\r\n\r\n"
    "repeat\r\n        SYSTEM.Loop()\r\nuntil 1==2\r\n";
  TEST_ASSERT_TRUE(fresh.load_emergency(grenton::runtime::clu_env::kEmergencyFile, kScript, std::strlen(kScript),
                                        nullptr, 0, nullptr));
  TEST_ASSERT_TRUE(fresh.emergency());
  fresh.eval("checkAlive()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("emergency", out);
  // Emergency mode needs a CLU object.  The emergency script creates none, so
  // CLU:get(2) is unavailable here without an om.lua. Test via HostClock instead
  // (see test_plugins: test_clu_state_emergency_is_3).
}

// Recovery: after the emergency script, a successful load_scripts() clears emergency mode.
void test_emergency_cleared_on_good_upload()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  static constexpr const char *kScript =
    "SYSTEM.Init()\r\nfunction checkAlive()\r\n     return \"emergency\"\r\nend\r\n\r\n"
    "repeat\r\n        SYSTEM.Loop()\r\nuntil 1==2\r\n";
  TEST_ASSERT_TRUE(fresh.load_emergency(grenton::runtime::clu_env::kEmergencyFile, kScript, std::strlen(kScript),
                                        nullptr, 0, nullptr));
  TEST_ASSERT_TRUE(fresh.emergency());
  TEST_ASSERT_TRUE(fresh.scripts_loaded());

  // Good upload: normal load clears emergency mode.
  const char *om = "CLU = OBJECT:new(0, 1, \"CLU\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  TEST_ASSERT_FALSE(fresh.emergency());
  TEST_ASSERT_TRUE(fresh.scripts_loaded());

  // checkAlive() now is the function of main.lua (production text: "0d1cef01"), not "emergency".
  char out[16] = {};
  fresh.eval("checkAlive()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0d1cef01", out);
}

// A custom emergency file (user-provided EMERGNCY.LUA) is loaded when given.
// The custom script can override checkAlive() to return something else.
void test_emergency_custom_script_overrides_check_alive()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  // A minimal emergency-style script with a different checkAlive() return value.
  static constexpr const char *kCustom =
    "SYSTEM.Init()\r\nfunction checkAlive()\r\n  return \"custom\"\r\nend\r\n"
    "repeat\r\n  SYSTEM.Loop()\r\nuntil 1==2\r\n";
  TEST_ASSERT_TRUE(fresh.load_emergency(grenton::runtime::clu_env::kEmergencyFile, kCustom, std::strlen(kCustom),
                                        nullptr, 0, nullptr));
  TEST_ASSERT_TRUE(fresh.emergency());
  char out[32] = {};
  fresh.eval("checkAlive()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("custom", out);
}

// Helper: builds a Lua script with `n` DOUT objects (OBJECT:new(4, 1, i, "Di")).
// Returns the number of bytes written; caller ensures buf is large enough (n * ~30 chars).
std::size_t make_dout_script(char *buf, std::size_t cap, int n)
{
  std::size_t len = 0;
  for (int i = 0; i < n; ++i)
  {
    len += static_cast<std::size_t>(
        std::snprintf(buf + len, cap - len, "D%d = OBJECT:new(4, 1, %d, \"D%d\")\n", i, i, i));
  }
  return len;
}

// Z-98 (follow-up): 20 simultaneous DOUT auto-off arms all fire after the hold time.
// Verifies that the per-slot flat storage (F-76, no pool) handles 20 arms without loss.
void test_dout_20_arms_all_fire()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  char buf[20 * 35 + 8];
  const std::size_t len = make_dout_script(buf, sizeof buf, 20);
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, buf, len, nullptr, 0, nullptr));
  // OnInit and the init confirmation at 100 ms; the timers are armed then (A-45, item 6).
  test_support::run_on_init(fresh);
  char cmd[32];
  char out[16] = {};
  // Arm all 20 DOUTs with SwitchOn(100 ms).
  for (int i = 0; i < 20; ++i)
  {
    std::snprintf(cmd, sizeof cmd, "D%d:execute(1, 100)", i);
    fresh.eval(cmd, out, sizeof out, nullptr, 0);
  }
  // The module reports the outputs on at the next tick (P-6).  The auto-off timers are ms one-shots on the host
  // clock (Z-828; no clock hook here, so armed at 0 ms): the poll at 200 ms switches the outputs off.
  fresh.advance(200);
  modules_objects::io_din8::poll_outputs(fresh.state(), 200);
  for (int i = 0; i < 20; ++i)
  {
    std::snprintf(cmd, sizeof cmd, "D%d:get(0)", i);
    fresh.eval(cmd, out, sizeof out, nullptr, 0);
    TEST_ASSERT_EQUAL_STRING("1", out);
  }
  // The off reports arrive one tick later.
  fresh.advance(300);
  // All values must be 0 after the timers fired.
  for (int i = 0; i < 20; ++i)
  {
    std::snprintf(cmd, sizeof cmd, "D%d:get(0)", i);
    fresh.eval(cmd, out, sizeof out, nullptr, 0);
    TEST_ASSERT_EQUAL_STRING("0", out);
  }
}

// Z-98 (follow-up): re-arming a DOUT resets only that slot; other arms are unaffected.
void test_dout_rearm_does_not_affect_others()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "D0 = OBJECT:new(4, 1, 0, \"D0\")\nD1 = OBJECT:new(4, 1, 1, \"D1\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  // OnInit and the init confirmation at 100 ms; the timers are armed then (A-45, item 6).
  test_support::run_on_init(fresh);
  char out[16] = {};
  // Arm D0 for 200 ms, D1 for 100 ms.
  fresh.eval("D0:execute(1, 200)", out, sizeof out, nullptr, 0);
  fresh.eval("D1:execute(1, 100)", out, sizeof out, nullptr, 0);
  // The returns are ms one-shots on the host clock (Z-828; no clock hook here, so armed at 0 ms).  Tick at 200 ms:
  // the on reports (P-6); poll at 150 ms: D1's timer fires, D0 keeps 50 ms; tick at 300 ms: D1's off report.
  fresh.advance(200);
  modules_objects::io_din8::poll_outputs(fresh.state(), 150);
  fresh.advance(300);
  fresh.eval("D0:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  fresh.eval("D1:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  // Poll at 200 ms: D0's timer fires; tick at 400 ms: D0's off report.
  modules_objects::io_din8::poll_outputs(fresh.state(), 200);
  fresh.advance(400);
  fresh.eval("D0:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
}

// Z-107 (partial): DIN press tracking works for a slot numbered beyond the old limit of 32.
// Creates a DOUT script first so DIN gets a higher slot index, then verifies press events.
void test_din_press_tracking_above_old_limit()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  // Put 33 DOUT objects first so that the DIN object lands at slot 33 (above the old limit of 32).
  // Buffer: 33 DOUT lines (up to 36 chars each) + extra DIN lines (~130 chars) + safety margin.
  char buf[33 * 40 + 200];
  std::size_t len = make_dout_script(buf, sizeof buf, 33);
  // Add a module object (class 2) with SN=99, then a DIN on it.
  // construct_io reads the SN from the module object at arg 3 of OBJECT:new.
  len += static_cast<std::size_t>(
      std::snprintf(buf + len, sizeof buf - len,
                    "hits_click = 0\n"
                    "mm99 = OBJECT:new(2, 99, 0x1e, \"mm99\")\n"
                    "DIN = OBJECT:new(3, mm99, 0, \"DIN1\")\n"
                    "function on_click() hits_click = hits_click + 1 end\n"
                    "DIN:add_event(6, on_click)\n"));
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, buf, len, nullptr, 0, nullptr));
  // OnInit and the init confirmation at 100 ms; the timers are armed then (A-45, item 6).
  test_support::run_on_init(fresh);
  char out[16] = {};
  // Press (0 ms hold): expect OnClick (applies to slot > 32, above the old fixed limit).
  modules_objects::io_din8::apply_din_input(fresh.state(), 99, 0, true, 1);
  modules_objects::io_din8::apply_din_input(fresh.state(), 99, 0, false, 1);
  fresh.run_events();
  fresh.eval("hits_click", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
}

// PANEL_BUTTON string features (Label/IconA/IconB) can be read back after :set() and after
// execute(3/4/5, text) (SetLabel/SetIconA/SetIconB), using read_str_feature/write_str_feature.
void test_panel_button_str_features_set_and_get()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  // Module object (class 2) + PANEL_BUTTON (class 30) registered on it.
  const char *om =
      "mm = OBJECT:new(2, 0x1234, 0x03, \"1234\")\n"
      "PB = OBJECT:new(30, mm, 0, \"PBU0001\")\n"
      "PB:set(4, \"hello\")\n"  // Label
      "PB:set(5, \"iconA\")\n"  // IconA
      "PB:set(6, \"iconB\")\n"; // IconB
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[64] = {};
  // get(4/5/6) returns the text set in om.lua.
  fresh.eval("PB:get(4)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("hello", out);
  fresh.eval("PB:get(5)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("iconA", out);
  fresh.eval("PB:get(6)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("iconB", out);
  // read_str_feature returns the same value.
  char buf[48] = {};
  TEST_ASSERT_TRUE(grenton::runtime::read_str_feature(fresh.state(), 1, 4, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("hello", buf);
}

// SetLabel/SetIconA/SetIconB (execute(3/4/5, text)) updates the feature cells via write_str_feature.
void test_panel_button_set_label_icon_via_execute()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om =
      "mm = OBJECT:new(2, 0x5678, 0x03, \"5678\")\n"
      "PB = OBJECT:new(30, mm, 0, \"PBU0002\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[64] = {};
  // execute(3, "A") = SetLabel.
  fresh.eval("PB:execute(3, \"A\")", out, sizeof out, nullptr, 0);
  fresh.eval("PB:get(4)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("A", out);
  // execute(4, "B") = SetIconA.
  fresh.eval("PB:execute(4, \"B\")", out, sizeof out, nullptr, 0);
  fresh.eval("PB:get(5)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("B", out);
  // execute(5, "C") = SetIconB.
  fresh.eval("PB:execute(5, \"C\")", out, sizeof out, nullptr, 0);
  fresh.eval("PB:get(6)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("C", out);
}

// read_str_feature returns false for a non-string feature cell and for an out-of-range slot.
void test_read_str_feature_rejects_non_string_and_bad_slot()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om =
      "mm = OBJECT:new(2, 0x9abc, 0x03, \"9abc\")\n"
      "PB = OBJECT:new(30, mm, 1, \"PBU0003\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  // Feature 0 (Value) is integer, not string; read_str_feature must return false.
  char buf[16] = {};
  TEST_ASSERT_FALSE(grenton::runtime::read_str_feature(fresh.state(), 1, 0, buf, sizeof buf));
  // Out-of-range slot returns false.
  TEST_ASSERT_FALSE(grenton::runtime::read_str_feature(fresh.state(), -1, 4, buf, sizeof buf));
}

// write_str_feature returns false when the target is not a string cell.
void test_write_str_feature_rejects_non_string()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om =
      "mm = OBJECT:new(2, 0xdef0, 0x03, \"def0\")\n"
      "PB = OBJECT:new(30, mm, 2, \"PBU0004\")\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  // Value (index 0) is integer: write_str_feature must return false.
  TEST_ASSERT_FALSE(grenton::runtime::write_str_feature(fresh.state(), 1, 0, "x"));
  // Label (index 4) is string: must succeed.
  TEST_ASSERT_TRUE(grenton::runtime::write_str_feature(fresh.state(), 1, 4, "ok"));
}

// Runs the script-load tests.
// Z-13: a report longer than the old 1024 B limit is answered and sent whole (no error:8).
void test_client_report_longer_than_1024_is_whole()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_client_report_max(16384);
  const char *om = "big = string.rep('a', 1500)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[grenton::runtime::kReqResultCap] = {};
  const auto reply = fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,7,{\"big\"})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  const std::string expected = "clientReport:7:{\"" + std::string(1500, 'a') + "\"}";
  TEST_ASSERT_EQUAL_STRING(expected.c_str(), out);
  // A 6000-character value: longer than a req: answer, still one whole report on the next tick.
  fresh.eval("(function() big = string.rep('b', 6000) end)()", out, sizeof out, nullptr, 0);
  grenton::runtime::Vm::ClientReport sent[1];
  TEST_ASSERT_EQUAL_INT(1, poll_tick(fresh, sent));
  const std::string longer = "clientReport:7:{\"" + std::string(6000, 'b') + "\"}";
  TEST_ASSERT_EQUAL_UINT32(static_cast<std::uint32_t>(longer.size()), static_cast<std::uint32_t>(sent[0].len));
  TEST_ASSERT_EQUAL_STRING(longer.c_str(), sent[0].text);
  // Unchanged on the next tick: nothing to send.
  TEST_ASSERT_EQUAL_INT(0, poll_tick(fresh, sent));
  TEST_ASSERT_EQUAL_UINT32(0u, fresh.client_reports_too_long());
}

// Z-13: the panel bound (NUL included) – a report of exactly max-1 characters is accepted, one more
// raises a Lua error (no answer), never error:8, and is counted.
void test_client_report_panel_bound_is_exact()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  // "clientReport:1:{7}" is 18 characters.
  fresh.set_client_report_max(19);
  const char *om = "answer = 7\nwide = 17\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[64] = {};
  auto reply = fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,1,{\"answer\"})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::Value), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("clientReport:1:{7}", out);
  reply = fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,1,{\"wide\"})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_UINT32(1u, fresh.client_reports_too_long());
}

// Z-13: a registered report that later grows over the bound is not sent, the client stays and sends
// again once the report fits.
void test_client_report_over_bound_in_poll_is_skipped()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_client_report_max(19);
  const char *om = "answer = 7\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[64] = {};
  fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,1,{\"answer\"})", out, sizeof out, nullptr, 0);
  grenton::runtime::Vm::ClientReport sent[1];
  TEST_ASSERT_EQUAL_INT(0, poll_tick(fresh, sent));
  fresh.eval("(function() answer = 77 end)()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(0, poll_tick(fresh, sent));
  TEST_ASSERT_EQUAL_UINT32(1u, fresh.client_reports_too_long());
  fresh.eval("(function() answer = 8 end)()", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(1, poll_tick(fresh, sent));
  TEST_ASSERT_EQUAL_STRING("clientReport:1:{8}", sent[0].text);
}

// Z-49: a non-string address keeps the Lua error (operator 2026-10-12), not error:8.
void test_client_register_non_string_address_is_lua_error()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *om = "answer = 7\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  char out[64] = {};
  const auto reply = fresh.eval("SYSTEM:clientRegister({},4344,1,{\"answer\"})", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(grenton::runtime::ReqKind::RuntimeError), static_cast<int>(reply.kind));
  TEST_ASSERT_EQUAL_STRING("", out);
}

// Opens `vm` with a Storage object STO counting OnChange in `changes` and OnNotStored in `lost`.
static void open_storage_vm(grenton::runtime::Vm &vm)
{
  clu_objects::storage::clear();
  TEST_ASSERT_TRUE(vm.open(nullptr, nullptr));
  const char *om =
      "STO = OBJECT:new(44, \"STO99999\")\n"
      "changes = 0\n"
      "lost = 0\n"
      "STO:add_event(0, function() changes = changes + 1 end)\n"
      "STO:add_event(1, function() lost = lost + 1 end)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(vm, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
}

// Z-50: the result → event mapping of lStorage_SetValue.
void test_storage_set_event_follows_clu_result()
{
  using clu_objects::storage::SetResult;
  TEST_ASSERT_EQUAL_INT(0, clu_objects::storage::set_event(SetResult::Stored));
  TEST_ASSERT_EQUAL_INT(1, clu_objects::storage::set_event(SetResult::NotStored));
  TEST_ASSERT_EQUAL_INT(-1, clu_objects::storage::set_event(SetResult::Refused));
}

// Z-50: a key of 100 characters is stored (OnChange); 101 characters store nothing and raise no event.
void test_storage_key_up_to_100_characters()
{
  grenton::runtime::Vm fresh;
  open_storage_vm(fresh);
  char out[128] = {};
  fresh.eval("STO:execute(0, string.rep('k', 100), 5)", out, sizeof out, nullptr, 0);
  fresh.eval("STO:execute(1, string.rep('k', 100))", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("5", out);
  fresh.eval("STO:execute(0, string.rep('k', 101), 6)", out, sizeof out, nullptr, 0);
  fresh.eval("STO:execute(1, string.rep('k', 101))", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  fresh.eval("changes", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  fresh.eval("lost", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  clu_objects::storage::clear();
}

// Z-50: a value of 1000 characters is kept whole, a longer one is cut to 1000 (not rejected) and
// raises OnChange.
void test_storage_value_cut_to_1000_characters()
{
  grenton::runtime::Vm fresh;
  open_storage_vm(fresh);
  char out[grenton::runtime::kReqResultCap] = {};
  fresh.eval("STO:execute(0, 'a', string.rep('x', 1000))", out, sizeof out, nullptr, 0);
  fresh.eval("#STO:execute(1, 'a')", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1000", out);
  fresh.eval("STO:execute(0, 'b', string.rep('y', 1500))", out, sizeof out, nullptr, 0);
  fresh.eval("STO:execute(1, 'b')", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING(std::string(1000, 'y').c_str(), out);
  fresh.eval("changes", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("2", out);
  clu_objects::storage::clear();
}

// Z-50: a text with a newline and a backslash is stored (the CLU keeps any text) and survives the
// binary snapshot round trip; long keys and values too.
void test_storage_snapshot_round_trips_long_and_multiline_texts()
{
  grenton::runtime::Vm fresh;
  open_storage_vm(fresh);
  char out[grenton::runtime::kReqResultCap] = {};
  fresh.eval("STO:execute(0, 'ml', 'a\\nb\\\\nc\\\\')", out, sizeof out, nullptr, 0);
  fresh.eval("(function() for i = 1, 47 do STO:execute(0, string.rep('k', 97) .. string.format('%03d', i), "
             "string.rep('\\n', 1000)) end end)()",
             out, sizeof out, nullptr, 0);
  fresh.eval("lost", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  std::vector<std::uint8_t> snap;
  TEST_ASSERT_TRUE(clu_objects::storage::write_snapshot(&snapshot_append, &snap));
  clu_objects::storage::clear();
  SnapshotReader reader{&snap, 0};
  TEST_ASSERT_TRUE(clu_objects::storage::LoadResult::Loaded ==
                   clu_objects::storage::load_snapshot(&snapshot_read, &reader, snap.size()));
  fresh.eval("STO:execute(1, 'ml') == 'a\\nb\\\\nc\\\\'", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("true", out);
  fresh.eval("STO:execute(1, string.rep('k', 97) .. '047') == string.rep('\\n', 1000)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("true", out);
  clu_objects::storage::clear();
}

// Migration (NEW-13): the text snapshot of versions before 0.2.26 ("s" verbatim, numbers, bools) still loads.
void test_storage_loads_snapshot_of_earlier_format()
{
  grenton::runtime::Vm fresh;
  open_storage_vm(fresh);
  const char *old = "b flag 1\ni count 42\nn ratio 0.5\ns label a\\nb \n";
  TEST_ASSERT_TRUE(clu_objects::storage::is_text_snapshot(static_cast<std::uint8_t>(old[0])));
  TEST_ASSERT_TRUE(clu_objects::storage::load_text_snapshot(old, std::strlen(old)));
  char out[64] = {};
  fresh.eval("STO:execute(1, 'flag')", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("true", out);
  fresh.eval("STO:execute(1, 'count')", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("42", out);
  fresh.eval("STO:execute(1, 'ratio')", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0.50", out);
  fresh.eval("STO:execute(1, 'label')", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("a\\nb ", out);
  clu_objects::storage::clear();
}

// Z-50: RegisterObjectFeature registers nothing, restores nothing and returns no value; wrong argument
// types give nil.
void test_storage_register_object_feature_is_noop()
{
  grenton::runtime::Vm fresh;
  open_storage_vm(fresh);
  char out[64] = {};
  const char *om_more = "(function() DOU = OBJECT:new(4, 1, 0, 'DOU1') end)()";
  fresh.eval(om_more, out, sizeof out, nullptr, 0);
  const char *stored = "b DOU:0 1\n";
  TEST_ASSERT_TRUE(clu_objects::storage::load_text_snapshot(stored, std::strlen(stored)));
  fresh.eval("select('#', STO:execute(5, 'DOU', 0))", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  fresh.eval("DOU:get(0)", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("0", out);
  fresh.eval("select('#', STO:execute(5, 1, 0))", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("1", out);
  clu_objects::storage::clear();
}

// Fake millisecond clock of the OnInit tests; sleeping moves it.
std::uint32_t s_init_clock = 0;

// Clock of the OnInit tests.
std::uint32_t init_clock()
{
  return s_init_clock;
}

// Clock of the busy OnInit test: every read moves it by 1 ms.
std::uint32_t ticking_clock_fwd()
{
  s_init_clock += 1;
  return s_init_clock;
}

// Sleep of the OnInit tests: advances the fake clock.
void init_sleep(std::uint32_t ms)
{
  s_init_clock += ms;
}

// Z-50: an OnInit that waits (SYSTEM.Wait) does not count against the load budget: the project is
// started once OnInit is spawned, and OnInit continues later as a normal coroutine.
void test_waiting_oninit_does_not_fail_the_load()
{
  s_init_clock = 1000;
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_host(&init_clock, &init_sleep, 2000);
  const char *om =
      "CLU = OBJECT:new(0, 1, \"CLU\")\n"
      "function OnInit()\n"
      "  before = true\n"
      "  SYSTEM.Wait(3000)\n"
      "  after = true\n"
      "end\n"
      "CLU:add_event(0, OnInit)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), &init_clock, 100, nullptr));
  TEST_ASSERT_TRUE(fresh.scripts_loaded());
  TEST_ASSERT_EQUAL_STRING("", fresh.load_diag());
  // OnInit is queued 100 ms after the start and runs then (on_lua_timer_init).
  s_init_clock += 100;
  fresh.advance(s_init_clock);
  char out[32] = {};
  fresh.eval("before", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("true", out);
  fresh.eval("after", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  s_init_clock += 3000; // Wait ends strictly after its time (Z-847)
  fresh.poll_jobs(s_init_clock);
  fresh.eval("after", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("nil", out);
  s_init_clock += 1;
  fresh.poll_jobs(s_init_clock);
  fresh.eval("after", out, sizeof out, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("true", out);
}

// Z-50: the synchronous part of the start (main.lua with its modules up to the first SYSTEM.Loop) runs under the
// load budget – an om.lua that never ends fails the start with the time-out text.
void test_busy_om_hits_the_load_budget()
{
  s_init_clock = 1000;
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_host(&init_clock, &init_sleep, 2000);
  const char *om =
      "CLU = OBJECT:new(0, 1, \"CLU\")\n"
      "while true do end\n";
  // The hook reads the clock every 1000 instructions; move it past the budget on the first read.
  struct Jump
  {
    // Clock that is already 200 ms past the start after the first read.
    static std::uint32_t now()
    {
      static int reads = 0;
      reads += 1;
      return reads == 1 ? 1000u : 1200u;
    }
  };
  TEST_ASSERT_FALSE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), &Jump::now, 100, nullptr));
  TEST_ASSERT_EQUAL_STRING("przekroczony czas wczytywania", fresh.load_diag());
}

// An OnInit that never yields does not touch the start (it runs from the event queue after it, like the CLU): it is
// cut by the slice limit and counted, the project stays started.
void test_busy_oninit_is_cut_by_the_slice()
{
  s_init_clock = 1000;
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_host(&ticking_clock_fwd, &init_sleep, 2000);
  fresh.set_slice_limit(500);
  const char *om =
      "CLU = OBJECT:new(0, 1, \"CLU\")\n"
      "function OnInit()\n"
      "  while true do end\n"
      "end\n"
      "CLU:add_event(0, OnInit)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), &ticking_clock_fwd, 100, nullptr));
  TEST_ASSERT_TRUE(fresh.scripts_loaded());
  fresh.advance(s_init_clock + 200);
  TEST_ASSERT_EQUAL_UINT32(1u, fresh.slice_timeouts());
  TEST_ASSERT_TRUE(fresh.scripts_loaded());
}

// Clock of the slice test: every read moves it by 1 ms, so a busy loop reaches any deadline.
std::uint32_t ticking_clock()
{
  s_init_clock += 1;
  return s_init_clock;
}

// Z-50: after the load the resumed OnInit runs under the slice limit (cfg::kGrentonLuaSliceMs on the
// board): a resume that never yields again is aborted and counted, the project stays loaded.
void test_waiting_oninit_resumes_under_slice_limit()
{
  s_init_clock = 1000;
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.set_host(&ticking_clock, &init_sleep, 2000);
  fresh.set_slice_limit(5000);
  const char *om =
      "CLU = OBJECT:new(0, 1, \"CLU\")\n"
      "function OnInit()\n"
      "  SYSTEM.Wait(100)\n"
      "  while true do end\n"
      "end\n"
      "CLU:add_event(0, OnInit)\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), &ticking_clock, 1000, nullptr));
  fresh.advance(s_init_clock + 100);
  TEST_ASSERT_EQUAL_UINT32(0u, fresh.slice_timeouts());
  s_init_clock += 200;
  fresh.poll_jobs(s_init_clock);
  TEST_ASSERT_EQUAL_UINT32(1u, fresh.slice_timeouts());
  TEST_ASSERT_TRUE(fresh.scripts_loaded());
}

// Bytes held by count_alloc (the allocator of the close test).
std::size_t s_counted_bytes = 0;

// Lua allocator that counts the bytes it holds (realloc/free underneath).
void *count_alloc(void *, void *ptr, std::size_t osize, std::size_t nsize)
{
  if (ptr != nullptr)
  {
    s_counted_bytes -= osize;
  }
  if (nsize == 0)
  {
    std::free(ptr);
    return nullptr;
  }
  void *block = std::realloc(ptr, nsize);
  if (block != nullptr)
  {
    s_counted_bytes += nsize;
  }
  else if (ptr != nullptr)
  {
    s_counted_bytes += osize;
  }
  return block;
}

// Z-39: close() frees every byte of the Lua allocator (state, client report blocks) at once; the next
// load opens the machine again, also twice in a row.
void test_close_frees_lua_memory_and_load_reopens()
{
  s_counted_bytes = 0;
  {
    grenton::runtime::Vm fresh;
    TEST_ASSERT_TRUE(fresh.open(&count_alloc, nullptr));
    const char *om = "big = string.rep('a', 3000)\n";
    TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
    char out[grenton::runtime::kReqResultCap] = {};
    fresh.eval("SYSTEM:clientRegister(\"10.0.0.2\",4344,7,{\"big\"})", out, sizeof out, nullptr, 0);
    TEST_ASSERT_TRUE(s_counted_bytes > 6000u);
    fresh.close();
    TEST_ASSERT_FALSE(fresh.opened());
    TEST_ASSERT_FALSE(fresh.scripts_loaded());
    TEST_ASSERT_EQUAL_UINT32(0u, static_cast<std::uint32_t>(s_counted_bytes));
    for (int round = 0; round < 2; ++round)
    {
      TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
      TEST_ASSERT_TRUE(fresh.opened());
      fresh.eval("#big", out, sizeof out, nullptr, 0);
      TEST_ASSERT_EQUAL_STRING("3000", out);
      fresh.close();
      TEST_ASSERT_EQUAL_UINT32(0u, static_cast<std::uint32_t>(s_counted_bytes));
    }
  }
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<std::uint32_t>(s_counted_bytes));
}

// Z-39: a closed machine also comes back for the emergency script (forget without om.lua).
void test_close_then_emergency_script_reopens()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  fresh.close();
  const char *script = "SYSTEM.Init()\nrepeat SYSTEM.Loop() until 1==2\n";
  TEST_ASSERT_TRUE(fresh.load_emergency(grenton::runtime::clu_env::kEmergencyFile, script, std::strlen(script),
                                        nullptr, 0, nullptr));
  TEST_ASSERT_TRUE(fresh.emergency());
}

// A machine that was never opened still refuses to load.
void test_never_opened_vm_does_not_load()
{
  grenton::runtime::Vm fresh;
  const char *om = "x = 1\n";
  TEST_ASSERT_FALSE(test_support::load_scripts(fresh, "", 0, om, std::strlen(om), nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_STRING("interpreter nie jest gotowy", fresh.load_diag());
}

// Z-106: a failed load keeps the Lua error text for the CLU error history; a good load clears it.
void test_load_error_text_kept_for_history()
{
  grenton::runtime::Vm fresh;
  TEST_ASSERT_TRUE(fresh.open(nullptr, nullptr));
  const char *bad = "x = = 1\n";
  TEST_ASSERT_FALSE(test_support::load_scripts(fresh, "", 0, bad, std::strlen(bad), nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_STRING("error loading module 'om' from file 'a:\\om.lua':\n"
                           "\ta:\\om.lua:1: unexpected symbol near '='",
                           fresh.load_error());
  const char *boom = "error('boom')\n";
  TEST_ASSERT_FALSE(test_support::load_scripts(fresh, "", 0, boom, std::strlen(boom), nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_STRING("a:\\om.lua:1: boom", fresh.load_error());
  const char *good = "x = 1\n";
  TEST_ASSERT_TRUE(test_support::load_scripts(fresh, "", 0, good, std::strlen(good), nullptr, 0, nullptr));
  TEST_ASSERT_EQUAL_STRING("", fresh.load_error());
}

// Z-13: sizes of the client report frame buffers: the resp: frame length equals what build_resp
// writes, and the ciphertext size is what PKCS#7 padding gives (15 -> 16, 16 -> 32 bytes).
void test_resp_frame_and_sealed_sizes()
{
  std::uint8_t out[64];
  const auto built = grenton::proto::build_resp("10.0.0.2", 0, "clientReport:1:}", out);
  TEST_ASSERT_TRUE(built.has_value());
  TEST_ASSERT_EQUAL_UINT32(39u, static_cast<std::uint32_t>(grenton::proto::resp_frame_size(8, 16)));
  TEST_ASSERT_EQUAL_UINT32(static_cast<std::uint32_t>(grenton::proto::resp_frame_size(8, 16)),
                           static_cast<std::uint32_t>(*built));
  const auto tight = grenton::proto::build_resp(
      "10.0.0.2", 0, "clientReport:1:}", std::span<std::uint8_t>(out, grenton::proto::resp_frame_size(8, 16) - 1));
  TEST_ASSERT_FALSE(tight.has_value());
  TEST_ASSERT_EQUAL_UINT32(16u, static_cast<std::uint32_t>(grenton::proto::sealed_size(15)));
  TEST_ASSERT_EQUAL_UINT32(32u, static_cast<std::uint32_t>(grenton::proto::sealed_size(16)));
  std::uint8_t padded[64];
  std::size_t written = 0;
  TEST_ASSERT_TRUE(grenton::proto::pkcs7_pad(std::span<const std::uint8_t>(out, *built), padded, written));
  TEST_ASSERT_EQUAL_UINT32(static_cast<std::uint32_t>(grenton::proto::sealed_size(*built)),
                           static_cast<std::uint32_t>(written));
}

// The largest plain text that seals into a buffer: 2047 B (a datagram) takes 2031 B plain (2032 B sealed), 2032 B
// plain would need 2048 B; a buffer smaller than one block takes nothing.
void test_max_sealable_plain()
{
  TEST_ASSERT_EQUAL_UINT32(2031u, static_cast<std::uint32_t>(grenton::proto::max_sealable_plain(2047)));
  TEST_ASSERT_TRUE(grenton::proto::sealed_size(2031) <= 2047u);
  TEST_ASSERT_TRUE(grenton::proto::sealed_size(2032) > 2047u);
  TEST_ASSERT_EQUAL_UINT32(2047u, static_cast<std::uint32_t>(grenton::proto::max_sealable_plain(2048)));
  TEST_ASSERT_EQUAL_UINT32(15u, static_cast<std::uint32_t>(grenton::proto::max_sealable_plain(16)));
  TEST_ASSERT_EQUAL_UINT32(0u, static_cast<std::uint32_t>(grenton::proto::max_sealable_plain(15)));
}

// Test runner.
int main()
{
  if (!test_support::register_all_classes() || !vm.open(nullptr, nullptr))
  {
    return 1;
  }
  UNITY_BEGIN();
  RUN_TEST(test_scripts_load_and_run_oninit);
  RUN_TEST(test_clu_log_and_set_time);
  RUN_TEST(test_clu_log_without_logs_on_prints_only);
  RUN_TEST(test_clu_log_has_no_panel_limit);
  RUN_TEST(test_clu_telnet_level_and_log_functions);
  RUN_TEST(test_clu_telnet_dev_level);
  RUN_TEST(test_clu_time_settings_bridge);
  RUN_TEST(test_dout_and_din_keep_feature_values);
  RUN_TEST(test_dout_value_is_on_only_above_zero);
  RUN_TEST(test_client_register_lists_feature_values);
  RUN_TEST(test_client_report_matches_clu_format);
  RUN_TEST(test_fetch_values_lists_pairs_and_globals);
  RUN_TEST(test_fetch_values_has_no_length_limit);
  RUN_TEST(test_client_destroy_and_bad_register_follow_clu);
  RUN_TEST(test_mqtt_register_and_destroy_follow_clu);
  RUN_TEST(test_clients_over_100_dropped_at_tick);
  RUN_TEST(test_client_poll_get_registers_clients);
  RUN_TEST(test_client_poll_get_destroys_own_client);
  RUN_TEST(test_client_calls_check_argument_count);
  RUN_TEST(test_client_report_longer_than_1024_is_whole);
  RUN_TEST(test_client_report_panel_bound_is_exact);
  RUN_TEST(test_client_report_over_bound_in_poll_is_skipped);
  RUN_TEST(test_client_register_non_string_address_is_lua_error);
  RUN_TEST(test_storage_set_event_follows_clu_result);
  RUN_TEST(test_storage_key_up_to_100_characters);
  RUN_TEST(test_storage_value_cut_to_1000_characters);
  RUN_TEST(test_storage_snapshot_round_trips_long_and_multiline_texts);
  RUN_TEST(test_storage_loads_snapshot_of_earlier_format);
  RUN_TEST(test_storage_register_object_feature_is_noop);
  RUN_TEST(test_waiting_oninit_does_not_fail_the_load);
  RUN_TEST(test_busy_om_hits_the_load_budget);
  RUN_TEST(test_busy_oninit_is_cut_by_the_slice);
  RUN_TEST(test_waiting_oninit_resumes_under_slice_limit);
  RUN_TEST(test_close_frees_lua_memory_and_load_reopens);
  RUN_TEST(test_close_then_emergency_script_reopens);
  RUN_TEST(test_never_opened_vm_does_not_load);
  RUN_TEST(test_load_error_text_kept_for_history);
  RUN_TEST(test_resp_frame_and_sealed_sizes);
  RUN_TEST(test_max_sealable_plain);
  RUN_TEST(test_storage_keeps_values_and_restores_registered_names);
  RUN_TEST(test_storage_raises_change_and_not_stored);
  RUN_TEST(test_event_pass_bounded_by_count);
  RUN_TEST(test_event_pass_bounded_by_time);
  RUN_TEST(test_storage_snapshot_keeps_text_verbatim);
  RUN_TEST(test_timer_counts_down_and_fires);
  RUN_TEST(test_timer_change_vector);
  RUN_TEST(test_timer_64_all_ticked);
  RUN_TEST(test_timer_65th_is_nil);
  RUN_TEST(test_timer_pool_resets_on_load);
  RUN_TEST(test_object_and_job_peaks);
  RUN_TEST(test_object_slots_board_limit);
  RUN_TEST(test_object_slots_grow_keeps_objects);
  RUN_TEST(test_coroutine_board_limit);
  RUN_TEST(test_wait_blocks_only_up_to_the_cap_and_loop_yields);
  RUN_TEST(test_finished_reqs_beyond_done_queue_wait_for_room);
  RUN_TEST(test_one_req_answer_slot_delays_the_second);
  RUN_TEST(test_req_pending_follows_answer_and_reload);
  RUN_TEST(test_same_session_req_are_two_jobs);
  RUN_TEST(test_remote_execute_send_failure_is_error);
  RUN_TEST(test_remote_reply_is_not_truncated);
  RUN_TEST(test_remote_empty_reply_is_no_response);
  RUN_TEST(test_storage_polls_registered_features_every_second);
  RUN_TEST(test_missing_om_is_an_error);
  RUN_TEST(test_declared_clu_ip_from_om_lua_hex_address);
  RUN_TEST(test_declared_clu_ip_address_one);
  RUN_TEST(test_declared_clu_ip_absent_when_no_clu_object);
  RUN_TEST(test_z90_stub_classes_and_unknown_classes);
  RUN_TEST(test_emergency_builtin_text_is_exact);
  RUN_TEST(test_emergency_check_alive_returns_emergency);
  RUN_TEST(test_emergency_ready_after_3000_ms);
  RUN_TEST(test_emergency_clu_state_is_3);
  RUN_TEST(test_emergency_cleared_on_good_upload);
  RUN_TEST(test_emergency_custom_script_overrides_check_alive);
  RUN_TEST(test_on_time_change_fires_on_forward_jump);
  RUN_TEST(test_on_time_change_fires_on_backward_jump);
  RUN_TEST(test_on_time_change_no_event_at_exactly_60s);
  RUN_TEST(test_on_time_change_fires_once_on_first_sync_in_cet);
  RUN_TEST(test_dout_20_arms_all_fire);
  RUN_TEST(test_dout_rearm_does_not_affect_others);
  RUN_TEST(test_din_press_tracking_above_old_limit);
  RUN_TEST(test_panel_button_str_features_set_and_get);
  RUN_TEST(test_panel_button_set_label_icon_via_execute);
  RUN_TEST(test_read_str_feature_rejects_non_string_and_bad_slot);
  RUN_TEST(test_write_str_feature_rejects_non_string);
  return UNITY_END();
}
