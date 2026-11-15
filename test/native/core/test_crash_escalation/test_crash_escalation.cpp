// Tests of lib/core/crash_escalation: task to subsystem, culprit and stale dump, counters, every threshold of the
// boot decision below, at and above, cleared counters, the Rescue restart filter and the Minimal web routes.
// Run: bash .claude/skills/openclu-coding/test.sh test_crash_escalation

#include <unity.h>

#include <cstdint>
#include <initializer_list>

#include "crash_escalation.h"

using namespace crash_escalation;

namespace
{

// The default thresholds of docs/stack-audit.md 3.3 (cfg::kCrash* in the firmware): part 2, web off 4, safe mode 4,
// Rescue 8 crashes or 6 fault restarts.
constexpr Thresholds kT{2, 4, 4, 8, 6};

// Counters with `n` crashes of subsystem `s` (and the same crash streak).
Counters crashes_of(Subsystem s, std::uint8_t n)
{
  Counters c;
  for (std::uint8_t i = 0; i < n; ++i)
  {
    record(c, BootKind::Crash, s);
  }
  return c;
}

} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// The tfbus task (tfbus image) counts as the Grenton subsystem, in and after setup(); a name that only starts with
// it does not.
void test_tfbus_task_maps_to_grenton()
{
  TEST_ASSERT_EQUAL(Subsystem::Grenton, subsystem_of_task("tfbus", false));
  TEST_ASSERT_EQUAL(Subsystem::Grenton, subsystem_of_task("tfbus", true));
  TEST_ASSERT_EQUAL(Subsystem::Unknown, subsystem_of_task("tfbusx", false));
}

// The portal task (startupPortal exchange off the net task, Z-853) counts as the Net subsystem, in and after setup();
// a name that only starts with it does not.
void test_portal_task_maps_to_net()
{
  TEST_ASSERT_EQUAL(Subsystem::Net, subsystem_of_task("portal", false));
  TEST_ASSERT_EQUAL(Subsystem::Net, subsystem_of_task("portal", true));
  TEST_ASSERT_EQUAL(Subsystem::Unknown, subsystem_of_task("portalx", false));
}

// Every task of the table maps to its subsystem; loopTask only during setup() is Boot.
void test_task_names_map_to_subsystems()
{
  TEST_ASSERT_EQUAL(Subsystem::Grenton, subsystem_of_task("clu", false));
  TEST_ASSERT_EQUAL(Subsystem::Plugins, subsystem_of_task("cluplug", false));
  TEST_ASSERT_EQUAL(Subsystem::Plugins, subsystem_of_task("cluio", false));
  TEST_ASSERT_EQUAL(Subsystem::Plugins, subsystem_of_task("mqtt_task", false));
  TEST_ASSERT_EQUAL(Subsystem::Ui, subsystem_of_task("ui", false));
  TEST_ASSERT_EQUAL(Subsystem::Web, subsystem_of_task("httpd", false));
  TEST_ASSERT_EQUAL(Subsystem::Web, subsystem_of_task("http_ota", false));
  TEST_ASSERT_EQUAL(Subsystem::Net, subsystem_of_task("net", false));
  TEST_ASSERT_EQUAL(Subsystem::Net, subsystem_of_task("tiT", false));
  TEST_ASSERT_EQUAL(Subsystem::Net, subsystem_of_task("sys_evt", false));
  TEST_ASSERT_EQUAL(Subsystem::Net, subsystem_of_task("wifi", false));
  TEST_ASSERT_EQUAL(Subsystem::Net, subsystem_of_task("arduino_events", false));
  TEST_ASSERT_EQUAL(Subsystem::Boot, subsystem_of_task("loopTask", true));
  TEST_ASSERT_EQUAL(Subsystem::Unknown, subsystem_of_task("loopTask", false));
}

// Unknown, empty and missing names are Unknown; a name is matched whole ("grenton2", "uix" are not).
void test_unknown_task_names()
{
  TEST_ASSERT_EQUAL(Subsystem::Unknown, subsystem_of_task("IDLE0", false));
  TEST_ASSERT_EQUAL(Subsystem::Unknown, subsystem_of_task("esp_timer", true));
  TEST_ASSERT_EQUAL(Subsystem::Unknown, subsystem_of_task("logcon", false));
  TEST_ASSERT_EQUAL(Subsystem::Unknown, subsystem_of_task("grenton2", false));
  TEST_ASSERT_EQUAL(Subsystem::Unknown, subsystem_of_task("uix", false));
  TEST_ASSERT_EQUAL(Subsystem::Unknown, subsystem_of_task("", true));
  TEST_ASSERT_EQUAL(Subsystem::Unknown, subsystem_of_task(nullptr, true));
}

// HeapLow counts against Unknown, LuaPanic against Grenton; the other restarts are no faults.
void test_fault_restart_subsystems()
{
  TEST_ASSERT_EQUAL(Subsystem::Unknown, subsystem_of_restart(Restart::HeapLow));
  TEST_ASSERT_EQUAL(Subsystem::Grenton, subsystem_of_restart(Restart::LuaPanic));
  TEST_ASSERT_EQUAL(Subsystem::Count, subsystem_of_restart(Restart::User));
  TEST_ASSERT_EQUAL(Subsystem::Count, subsystem_of_restart(Restart::Ota));
  TEST_ASSERT_EQUAL(Subsystem::Count, subsystem_of_restart(Restart::Other));
}

// A dump with the checksum read at an earlier boot is stale; no dump is never new.
void test_stale_dump_is_not_new()
{
  TEST_ASSERT_TRUE(dump_is_new(true, 0x1234, 0x9999));
  TEST_ASSERT_FALSE(dump_is_new(true, 0x1234, 0x1234));
  TEST_ASSERT_FALSE(dump_is_new(false, 0x1234, 0x9999));
}

// Task watchdog: the watchdog name (even with a new dump); panic: the task of a new dump only.
void test_culprit_choice()
{
  TEST_ASSERT_EQUAL_STRING("ui", pick_culprit(true, "ui", true, "IDLE0"));
  TEST_ASSERT_EQUAL_STRING("", pick_culprit(true, nullptr, true, "IDLE0"));
  TEST_ASSERT_EQUAL_STRING("clu", pick_culprit(false, "ui", true, "clu"));
  TEST_ASSERT_EQUAL_STRING("", pick_culprit(false, "ui", false, "clu"));
  TEST_ASSERT_EQUAL_STRING("", pick_culprit(false, nullptr, true, nullptr));
}

// Task watchdog name: the caught one first, the feed-age culprit when none was caught (Z-726: cluplug then counts
// against plugins, not unknown), "" without either.
void test_watchdog_task_fallback()
{
  TEST_ASSERT_EQUAL_STRING("cluplug", watchdog_task("cluplug", "clu"));
  TEST_ASSERT_EQUAL_STRING("cluplug", watchdog_task("", "cluplug"));
  TEST_ASSERT_EQUAL_STRING("cluplug", watchdog_task(nullptr, "cluplug"));
  TEST_ASSERT_EQUAL_STRING("", watchdog_task("", nullptr));
  TEST_ASSERT_EQUAL_STRING("", watchdog_task(nullptr, ""));
  TEST_ASSERT_EQUAL(static_cast<int>(Subsystem::Plugins),
                    static_cast<int>(subsystem_of_task(pick_culprit(true, watchdog_task("", "cluplug"), true, "tiT"),
                                                       false)));
}

// A crash bumps the streak and its subsystem; a fault restart the restart streak and its subsystem; Clean nothing.
void test_record_counts()
{
  Counters c;
  record(c, BootKind::Crash, Subsystem::Web);
  record(c, BootKind::FaultRestart, Subsystem::Grenton);
  record(c, BootKind::Clean, Subsystem::Net);
  TEST_ASSERT_EQUAL_UINT32(1, c.crash_streak);
  TEST_ASSERT_EQUAL_UINT8(1, c.sw_restart_streak);
  TEST_ASSERT_EQUAL_UINT8(1, c.crash_by[static_cast<std::uint8_t>(Subsystem::Web)]);
  TEST_ASSERT_EQUAL_UINT8(1, c.crash_by[static_cast<std::uint8_t>(Subsystem::Grenton)]);
  TEST_ASSERT_EQUAL_UINT8(0, c.crash_by[static_cast<std::uint8_t>(Subsystem::Net)]);
  // A subsystem out of range (a restart that is no fault) only counts the streak.
  record(c, BootKind::Crash, Subsystem::Count);
  TEST_ASSERT_EQUAL_UINT32(2, c.crash_streak);
}

// The counters stop at their maximum instead of wrapping.
void test_record_saturates()
{
  Counters c;
  c.crash_streak = kMaxCrashStreak;
  c.sw_restart_streak = 0xFF;
  c.crash_by[0] = 0xFF;
  record(c, BootKind::Crash, Subsystem::Grenton);
  record(c, BootKind::FaultRestart, Subsystem::Grenton);
  TEST_ASSERT_EQUAL_UINT32(kMaxCrashStreak, c.crash_streak);
  TEST_ASSERT_EQUAL_UINT8(0xFF, c.sw_restart_streak);
  TEST_ASSERT_EQUAL_UINT8(0xFF, c.crash_by[0]);
}

// Cleared counters give a normal boot.
void test_cleared_counters_give_normal_boot()
{
  Counters c = crashes_of(Subsystem::Grenton, 9);
  record(c, BootKind::FaultRestart, Subsystem::Unknown);
  clear(c);
  TEST_ASSERT_EQUAL_UINT32(0, c.crash_streak);
  TEST_ASSERT_EQUAL_UINT8(0, c.sw_restart_streak);
  const Decision d = decide(c, kT);
  TEST_ASSERT_EQUAL_UINT8(0, d.disabled_mask);
  TEST_ASSERT_EQUAL(WebMode::Full, d.web);
  TEST_ASSERT_EQUAL(NetMode::Normal, d.net);
  TEST_ASSERT_EQUAL(SettingsMode::Stored, d.settings);
  TEST_ASSERT_EQUAL(Level::Normal, d.level);
}

// is_clear: true only with every streak and count zero (one crash of any part, or one fault restart, is not clear).
void test_is_clear()
{
  Counters c;
  TEST_ASSERT_TRUE(is_clear(c));
  c.crash_by[static_cast<std::uint8_t>(Subsystem::Unknown)] = 1;
  TEST_ASSERT_FALSE(is_clear(c));
  clear(c);
  c.sw_restart_streak = 1;
  TEST_ASSERT_FALSE(is_clear(c));
  clear(c);
  c.crash_streak = 1;
  TEST_ASSERT_FALSE(is_clear(c));
  clear(c);
  TEST_ASSERT_TRUE(is_clear(c));
}

// Grenton, Plugins and Ui: on after 1 crash, off at 2 and above; only that subsystem.
void test_part_threshold_per_subsystem()
{
  for (const Subsystem s : {Subsystem::Grenton, Subsystem::Plugins, Subsystem::Ui})
  {
    const Decision below = decide(crashes_of(s, 1), kT);
    TEST_ASSERT_FALSE(below.disabled(s));
    TEST_ASSERT_EQUAL(Level::Normal, below.level);
    const Decision at = decide(crashes_of(s, 2), kT);
    TEST_ASSERT_TRUE(at.disabled(s));
    TEST_ASSERT_EQUAL_UINT8(1u << static_cast<std::uint8_t>(s), at.disabled_mask);
    TEST_ASSERT_EQUAL(Level::Limited, at.level);
    TEST_ASSERT_TRUE(decide(crashes_of(s, 3), kT).disabled(s));
  }
}

// Any 4 crashes in a row switch the screen UI off (the safe mode), 3 do not.
void test_safe_mode_threshold()
{
  Counters c = crashes_of(Subsystem::Unknown, 3);
  TEST_ASSERT_FALSE(decide(c, kT).disabled(Subsystem::Ui));
  record(c, BootKind::Crash, Subsystem::Unknown);
  const Decision at = decide(c, kT);
  TEST_ASSERT_TRUE(at.disabled(Subsystem::Ui));
  TEST_ASSERT_FALSE(at.disabled(Subsystem::Grenton));
  TEST_ASSERT_EQUAL(Level::Limited, at.level);
  record(c, BootKind::Crash, Subsystem::Unknown);
  TEST_ASSERT_TRUE(decide(c, kT).disabled(Subsystem::Ui));
}

// Web: 1 full, 2 and 3 Minimal, 4 and 5 Off with the access point only.
void test_web_thresholds()
{
  TEST_ASSERT_EQUAL(WebMode::Full, decide(crashes_of(Subsystem::Web, 1), kT).web);
  TEST_ASSERT_EQUAL(WebMode::Minimal, decide(crashes_of(Subsystem::Web, 2), kT).web);
  const Decision three = decide(crashes_of(Subsystem::Web, 3), kT);
  TEST_ASSERT_EQUAL(WebMode::Minimal, three.web);
  TEST_ASSERT_EQUAL(NetMode::Normal, three.net);
  const Decision four = decide(crashes_of(Subsystem::Web, 4), kT);
  TEST_ASSERT_EQUAL(WebMode::Off, four.web);
  TEST_ASSERT_EQUAL(NetMode::ApOnly, four.net);
  TEST_ASSERT_EQUAL(Level::Limited, four.level);
  TEST_ASSERT_EQUAL(WebMode::Off, decide(crashes_of(Subsystem::Web, 5), kT).web);
}

// Net: 1 normal, 2 and above the factory AP; a net crash count also wins over the web's ApOnly.
void test_net_threshold()
{
  TEST_ASSERT_EQUAL(NetMode::Normal, decide(crashes_of(Subsystem::Net, 1), kT).net);
  TEST_ASSERT_EQUAL(NetMode::FactoryAp, decide(crashes_of(Subsystem::Net, 2), kT).net);
  TEST_ASSERT_EQUAL(NetMode::FactoryAp, decide(crashes_of(Subsystem::Net, 3), kT).net);
  Counters c;
  c.crash_by[static_cast<std::uint8_t>(Subsystem::Web)] = 4;
  c.crash_by[static_cast<std::uint8_t>(Subsystem::Net)] = 2;
  const Decision both = decide(c, kT);
  TEST_ASSERT_EQUAL(WebMode::Off, both.web);
  TEST_ASSERT_EQUAL(NetMode::FactoryAp, both.net);
}

// Boot: 1 stored settings, 2 and above the defaults.
void test_boot_threshold()
{
  TEST_ASSERT_EQUAL(SettingsMode::Stored, decide(crashes_of(Subsystem::Boot, 1), kT).settings);
  const Decision at = decide(crashes_of(Subsystem::Boot, 2), kT);
  TEST_ASSERT_EQUAL(SettingsMode::Defaults, at.settings);
  TEST_ASSERT_EQUAL(Level::Limited, at.level);
  TEST_ASSERT_EQUAL(SettingsMode::Defaults, decide(crashes_of(Subsystem::Boot, 3), kT).settings);
}

// 7 crashes in a row are not Rescue, 8 and 9 are: all optional parts off, web Minimal (also over Off), factory AP.
void test_rescue_by_crash_streak()
{
  Counters c;
  c.crash_streak = 7;
  TEST_ASSERT_EQUAL(Level::Limited, decide(c, kT).level);
  c.crash_streak = 8;
  c.crash_by[static_cast<std::uint8_t>(Subsystem::Web)] = 8;
  c.crash_by[static_cast<std::uint8_t>(Subsystem::Boot)] = 0;
  const Decision at = decide(c, kT);
  TEST_ASSERT_EQUAL(Level::Rescue, at.level);
  TEST_ASSERT_TRUE(at.disabled(Subsystem::Grenton));
  TEST_ASSERT_TRUE(at.disabled(Subsystem::Plugins));
  TEST_ASSERT_TRUE(at.disabled(Subsystem::Ui));
  TEST_ASSERT_EQUAL(WebMode::Minimal, at.web);
  TEST_ASSERT_EQUAL(NetMode::FactoryAp, at.net);
  TEST_ASSERT_EQUAL(SettingsMode::Stored, at.settings);
  c.crash_streak = 9;
  TEST_ASSERT_EQUAL(Level::Rescue, decide(c, kT).level);
}

// 5 fault restarts in a row are not Rescue, 6 and 7 are; the settings choice of a boot crash stays in Rescue.
void test_rescue_by_fault_restarts()
{
  Counters c;
  c.sw_restart_streak = 5;
  TEST_ASSERT_EQUAL(Level::Normal, decide(c, kT).level);
  c.sw_restart_streak = 6;
  c.crash_by[static_cast<std::uint8_t>(Subsystem::Boot)] = 2;
  const Decision at = decide(c, kT);
  TEST_ASSERT_EQUAL(Level::Rescue, at.level);
  TEST_ASSERT_EQUAL(SettingsMode::Defaults, at.settings);
  c.sw_restart_streak = 7;
  TEST_ASSERT_EQUAL(Level::Rescue, decide(c, kT).level);
}

// Two Lua panics in a row (fault restarts against Grenton) switch Grenton off.
void test_two_lua_panics_disable_grenton()
{
  Counters c;
  record(c, BootKind::FaultRestart, subsystem_of_restart(Restart::LuaPanic));
  TEST_ASSERT_FALSE(decide(c, kT).disabled(Subsystem::Grenton));
  record(c, BootKind::FaultRestart, subsystem_of_restart(Restart::LuaPanic));
  TEST_ASSERT_TRUE(decide(c, kT).disabled(Subsystem::Grenton));
  TEST_ASSERT_EQUAL_UINT32(0, c.crash_streak);
}

// Rescue refuses every restart but the user's reboot and OTA; the other levels refuse none.
void test_restart_filter()
{
  for (const Restart r : {Restart::User, Restart::Ota, Restart::HeapLow, Restart::LuaPanic, Restart::Other})
  {
    TEST_ASSERT_TRUE(restart_allowed(Level::Normal, r));
    TEST_ASSERT_TRUE(restart_allowed(Level::Limited, r));
  }
  TEST_ASSERT_TRUE(restart_allowed(Level::Rescue, Restart::User));
  TEST_ASSERT_TRUE(restart_allowed(Level::Rescue, Restart::Ota));
  TEST_ASSERT_FALSE(restart_allowed(Level::Rescue, Restart::HeapLow));
  TEST_ASSERT_FALSE(restart_allowed(Level::Rescue, Restart::LuaPanic));
  TEST_ASSERT_FALSE(restart_allowed(Level::Rescue, Restart::Other));
}

// Minimal keeps exactly the status, log, core dump, OTA, reboot, login and page file routes.
void test_minimal_web_routes()
{
  for (const char *uri : {"/api/status", "/health/live", "/health/ready", "/api/logs", "/api/coredump", "/api/ota",
                          "/api/reboot", "/api/auth", "/*"})
  {
    TEST_ASSERT_TRUE_MESSAGE(web_route_allowed(WebMode::Minimal, uri), uri);
    TEST_ASSERT_TRUE(web_route_allowed(WebMode::Full, uri));
    TEST_ASSERT_FALSE(web_route_allowed(WebMode::Off, uri));
  }
  for (const char *uri : {"/api/config", "/api/power", "/api/selftest", "/api/clu/devices", "/api/plugins",
                          "/api/memory", "/api/status/x", "/api"})
  {
    TEST_ASSERT_FALSE_MESSAGE(web_route_allowed(WebMode::Minimal, uri), uri);
    TEST_ASSERT_TRUE(web_route_allowed(WebMode::Full, uri));
  }
  TEST_ASSERT_FALSE(web_route_allowed(WebMode::Minimal, nullptr));
}

// The product's list of minimal routes holds exactly today's nine URIs, in order.
void test_minimal_web_routes_list()
{
  const char *const expected[] = {"/api/status", "/health/live", "/health/ready", "/api/logs", "/api/coredump",
                                  "/api/ota",    "/api/reboot",  "/api/auth",     "/*"};
#define MINIMAL_ROUTE_ROW(uri) uri,
  const char *const listed[] = {CRASH_PARTS_MINIMAL_ROUTES(MINIMAL_ROUTE_ROW)};
#undef MINIMAL_ROUTE_ROW
  TEST_ASSERT_EQUAL_UINT(sizeof expected / sizeof expected[0], sizeof listed / sizeof listed[0]);
  for (std::size_t i = 0; i < sizeof expected / sizeof expected[0]; ++i)
  {
    TEST_ASSERT_EQUAL_STRING(expected[i], listed[i]);
  }
}

// API names of every value, and "?" out of range.
void test_api_names()
{
  TEST_ASSERT_EQUAL_STRING("clu", subsystem_name(Subsystem::Grenton));
  TEST_ASSERT_EQUAL_STRING("plugins", subsystem_name(Subsystem::Plugins));
  TEST_ASSERT_EQUAL_STRING("ui", subsystem_name(Subsystem::Ui));
  TEST_ASSERT_EQUAL_STRING("web", subsystem_name(Subsystem::Web));
  TEST_ASSERT_EQUAL_STRING("net", subsystem_name(Subsystem::Net));
  TEST_ASSERT_EQUAL_STRING("boot", subsystem_name(Subsystem::Boot));
  TEST_ASSERT_EQUAL_STRING("unknown", subsystem_name(Subsystem::Unknown));
  TEST_ASSERT_EQUAL_STRING("?", subsystem_name(Subsystem::Count));
  TEST_ASSERT_EQUAL_STRING("full", web_mode_name(WebMode::Full));
  TEST_ASSERT_EQUAL_STRING("minimal", web_mode_name(WebMode::Minimal));
  TEST_ASSERT_EQUAL_STRING("off", web_mode_name(WebMode::Off));
  TEST_ASSERT_EQUAL_STRING("normal", net_mode_name(NetMode::Normal));
  TEST_ASSERT_EQUAL_STRING("factory_ap", net_mode_name(NetMode::FactoryAp));
  TEST_ASSERT_EQUAL_STRING("ap_only", net_mode_name(NetMode::ApOnly));
  TEST_ASSERT_EQUAL_STRING("stored", settings_mode_name(SettingsMode::Stored));
  TEST_ASSERT_EQUAL_STRING("defaults", settings_mode_name(SettingsMode::Defaults));
  TEST_ASSERT_EQUAL_STRING("normal", level_name(Level::Normal));
  TEST_ASSERT_EQUAL_STRING("limited", level_name(Level::Limited));
  TEST_ASSERT_EQUAL_STRING("rescue", level_name(Level::Rescue));
}

// Runs the tests.
// Only User and Other wait for the OTA confirmation; nothing waits without a pending image.
void test_restart_waits_for_ota()
{
  using crash_escalation::Restart;
  TEST_ASSERT_TRUE(crash_escalation::restart_waits_for_ota(Restart::User, true));
  TEST_ASSERT_TRUE(crash_escalation::restart_waits_for_ota(Restart::Other, true));
  TEST_ASSERT_FALSE(crash_escalation::restart_waits_for_ota(Restart::Ota, true));
  TEST_ASSERT_FALSE(crash_escalation::restart_waits_for_ota(Restart::HeapLow, true));
  TEST_ASSERT_FALSE(crash_escalation::restart_waits_for_ota(Restart::LuaPanic, true));
  TEST_ASSERT_FALSE(crash_escalation::restart_waits_for_ota(Restart::User, false));
  TEST_ASSERT_FALSE(crash_escalation::restart_waits_for_ota(Restart::Other, false));
  TEST_ASSERT_FALSE(crash_escalation::restart_waits_for_ota(Restart::Ota, false));
  TEST_ASSERT_FALSE(crash_escalation::restart_waits_for_ota(Restart::HeapLow, false));
  TEST_ASSERT_FALSE(crash_escalation::restart_waits_for_ota(Restart::LuaPanic, false));
}

// Restart phase breadcrumb: range check, the "during a restart" decision and the names (Z-581).
void test_restart_phase()
{
  using crash_escalation::RestartPhase;
  TEST_ASSERT_TRUE(crash_escalation::restart_phase_of(0) == RestartPhase::None);
  TEST_ASSERT_TRUE(crash_escalation::restart_phase_of(1) == RestartPhase::Handlers);
  TEST_ASSERT_TRUE(crash_escalation::restart_phase_of(2) == RestartPhase::AfterHandlers);
  TEST_ASSERT_TRUE(crash_escalation::restart_phase_of(5) == RestartPhase::None);
  TEST_ASSERT_TRUE(crash_escalation::restart_phase_of(255) == RestartPhase::None);
  TEST_ASSERT_TRUE(crash_escalation::reset_during_restart(true, RestartPhase::Handlers));
  TEST_ASSERT_TRUE(crash_escalation::reset_during_restart(true, RestartPhase::AfterHandlers));
  TEST_ASSERT_FALSE(crash_escalation::reset_during_restart(true, RestartPhase::None));
  TEST_ASSERT_FALSE(crash_escalation::reset_during_restart(false, RestartPhase::AfterHandlers));
  TEST_ASSERT_EQUAL_STRING("in_handlers", crash_escalation::restart_phase_name(RestartPhase::Handlers));
  TEST_ASSERT_EQUAL_STRING("after_handlers", crash_escalation::restart_phase_name(RestartPhase::AfterHandlers));
  TEST_ASSERT_EQUAL_STRING("none", crash_escalation::restart_phase_name(RestartPhase::None));
}

// Display stop phases (Z-581, 0.5.1): raw values 3 and 4, the transitions of the ui and supervisor shutdown handlers
// and the reset-text names.
void test_restart_phase_display_stopped()
{
  using crash_escalation::RestartPhase;
  TEST_ASSERT_TRUE(crash_escalation::restart_phase_of(3) == RestartPhase::DisplayStopped);
  TEST_ASSERT_TRUE(crash_escalation::restart_phase_of(4) == RestartPhase::AfterHandlersDisplayStopped);
  TEST_ASSERT_TRUE(crash_escalation::phase_after_display_stop(RestartPhase::Handlers) == RestartPhase::DisplayStopped);
  TEST_ASSERT_TRUE(crash_escalation::phase_after_display_stop(RestartPhase::None) == RestartPhase::None);
  TEST_ASSERT_TRUE(crash_escalation::phase_after_display_stop(RestartPhase::AfterHandlers) ==
                   RestartPhase::AfterHandlers);
  TEST_ASSERT_TRUE(crash_escalation::phase_after_handlers(RestartPhase::DisplayStopped) ==
                   RestartPhase::AfterHandlersDisplayStopped);
  TEST_ASSERT_TRUE(crash_escalation::phase_after_handlers(RestartPhase::Handlers) == RestartPhase::AfterHandlers);
  TEST_ASSERT_TRUE(crash_escalation::phase_after_handlers(RestartPhase::None) == RestartPhase::AfterHandlers);
  TEST_ASSERT_TRUE(crash_escalation::reset_during_restart(true, RestartPhase::DisplayStopped));
  TEST_ASSERT_TRUE(crash_escalation::reset_during_restart(true, RestartPhase::AfterHandlersDisplayStopped));
  TEST_ASSERT_EQUAL_STRING("in_handlers/display_stopped",
                           crash_escalation::restart_phase_name(RestartPhase::DisplayStopped));
  TEST_ASSERT_EQUAL_STRING("after_handlers/display_stopped",
                           crash_escalation::restart_phase_name(RestartPhase::AfterHandlersDisplayStopped));
}

// OTA confirmation: each condition alone refuses; a task outside the expected mask does not matter (Z-896).
void test_ota_image_healthy_conditions()
{
  TEST_ASSERT_TRUE(ota_image_healthy(0b011, 0b111, true, true, true, 15000, 15000));
  TEST_ASSERT_TRUE(ota_image_healthy(0b011, 0b011, true, true, true, 0, 15000));
  TEST_ASSERT_FALSE(ota_image_healthy(0b011, 0b101, true, true, true, 0, 15000));
  TEST_ASSERT_FALSE(ota_image_healthy(0b011, 0b011, false, true, true, 0, 15000));
  TEST_ASSERT_FALSE(ota_image_healthy(0b011, 0b011, true, false, true, 0, 15000));
  TEST_ASSERT_FALSE(ota_image_healthy(0b011, 0b011, true, true, false, 0, 15000));
  TEST_ASSERT_FALSE(ota_image_healthy(0b011, 0b011, true, true, true, 15001, 15000));
}

// The highest priority wins whatever the order of the list; a tie goes to the longer feed age; empty gives nullptr.
void test_pick_starved_prefers_priority()
{
  const StarvedTask list[] = {{"portal", 1, 9000}, {"clu", 2, 7000}, {"net", 3, 6000}, {"logcon", 1, 9500}};
  TEST_ASSERT_EQUAL_STRING("net", pick_starved(list, 4)->name);
  const StarvedTask tie[] = {{"portal", 1, 9000}, {"logcon", 1, 9500}};
  TEST_ASSERT_EQUAL_STRING("logcon", pick_starved(tie, 2)->name);
  TEST_ASSERT_NULL(pick_starved(list, 0));
  TEST_ASSERT_NULL(pick_starved(nullptr, 3));
}

// A starved prio-1 network task is not a network crash, one above is; other subsystems stay (Z-897).
void test_subsystem_of_starved_low_priority_net()
{
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Subsystem::Unknown),
                        static_cast<int>(subsystem_of_starved("portal", 1, 1, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Subsystem::Net), static_cast<int>(subsystem_of_starved("net", 3, 1, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Subsystem::Plugins),
                        static_cast<int>(subsystem_of_starved("cluio", 1, 1, false)));
}

// Runs every test of this suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_ota_image_healthy_conditions);
  RUN_TEST(test_pick_starved_prefers_priority);
  RUN_TEST(test_subsystem_of_starved_low_priority_net);
  RUN_TEST(test_task_names_map_to_subsystems);
  RUN_TEST(test_tfbus_task_maps_to_grenton);
  RUN_TEST(test_portal_task_maps_to_net);
  RUN_TEST(test_unknown_task_names);
  RUN_TEST(test_fault_restart_subsystems);
  RUN_TEST(test_stale_dump_is_not_new);
  RUN_TEST(test_culprit_choice);
  RUN_TEST(test_watchdog_task_fallback);
  RUN_TEST(test_record_counts);
  RUN_TEST(test_record_saturates);
  RUN_TEST(test_cleared_counters_give_normal_boot);
  RUN_TEST(test_is_clear);
  RUN_TEST(test_part_threshold_per_subsystem);
  RUN_TEST(test_safe_mode_threshold);
  RUN_TEST(test_web_thresholds);
  RUN_TEST(test_net_threshold);
  RUN_TEST(test_boot_threshold);
  RUN_TEST(test_rescue_by_crash_streak);
  RUN_TEST(test_rescue_by_fault_restarts);
  RUN_TEST(test_two_lua_panics_disable_grenton);
  RUN_TEST(test_restart_filter);
  RUN_TEST(test_minimal_web_routes);
  RUN_TEST(test_minimal_web_routes_list);
  RUN_TEST(test_api_names);
  RUN_TEST(test_restart_waits_for_ota);
  RUN_TEST(test_restart_phase);
  RUN_TEST(test_restart_phase_display_stopped);
  return UNITY_END();
}
