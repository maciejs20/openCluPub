// Native tests of the fault evaluation and the /health/ready verdict (lib/diag/diag_faults fault_eval.h): every code
// of the areas sys, storage, net, portal, display and board on and off, the health codes of the CLU, plugin and
// TF-Bus areas, every health reason as a whole string, severities, reason order, the checks object, the time rules,
// the limit ratio and the Ethernet first-seen time.
// Run: bash .claude/skills/openclu-coding/test.sh test_fault_eval
#include <unity.h>

#include <array>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "fault_tracker.h"

using faults::Check;
using faults::Inputs;
using health_eval::Severity;
using ui_display_state::DisplayState;

namespace
{

// Sink that records "code|source" of every instance.
class Collect final : public faults::Sink
{
public:
  std::vector<std::string> got;
  // Records one instance.
  void add(uint8_t code, const char *source) override
  {
    got.push_back(std::string(faults::kFull[code].code) + "|" + source);
  }
  // Records a rest count as "code+n".
  void more(uint8_t code, uint16_t n) override
  {
    got.push_back(std::string(faults::kFull[code].code) + "+" + std::to_string(n));
  }
};

// Inputs of a healthy image: password set, SNTP time valid, storage mounted, no screen.
Inputs healthy()
{
  Inputs in;
  in.sys.admin_password_set = true;
  in.time.sntp_valid = true;
  in.time.grace_s = 300;
  in.board.warn_permille = 850;
  return in;
}

// The instances of `in`.
std::vector<std::string> run(const Inputs &in)
{
  Collect c;
  faults::evaluate(in, c);
  return c.got;
}

// One case: the setter and the single instance it must give.
struct Case
{
  const char *want;
  std::function<void(Inputs &)> set;
};

// Every code of the O1 areas with the input that raises it.
std::vector<Case> o1_cases()
{
  using portal_reg::State;
  return {
    { "sys.safeMode|openclu", [](Inputs &i) { i.sys.safe_mode = true; } },
    { "sys.rescueMode|openclu", [](Inputs &i) { i.sys.safe_mode = i.sys.rescue = true; } },
    { "sys.settingsUnreadable|settings", [](Inputs &i) { i.sys.settings_unreadable = true; } },
    { "sys.settingsErased|nvs", [](Inputs &i) { i.sys.nvs_erased = true; } },
    { "sys.nvsLow|nvs", [](Inputs &i) { i.sys.nvs_low = true; } },
    { "sys.settingsFieldsReset|settings", [](Inputs &i) { i.sys.fields_reset = true; } },
    { "sys.crashRestart|openclu", [](Inputs &i) { i.sys.crash_restart = true; } },
    { "sys.coredump|coredump", [](Inputs &i) { i.sys.coredump = true; } },
    { "sys.heapLow|memory", [](Inputs &i) { i.sys.heap_low = true; } },
    { "sys.stackLow|ui", [](Inputs &i) { i.sys.low_stack.add("ui"); } },
    { "sys.psramLow|psram", [](Inputs &i) { i.sys.psram_low = true; } },
    { "sys.webReplyNoMemory|web", [](Inputs &i) { i.sys.web_reply_nomem = 1; } },
    { "sys.webRequestNoMemory|web", [](Inputs &i) { i.sys.web_request_nomem = 1; } },
    { "sys.loginLocked|web", [](Inputs &i) { i.sys.login_locked = 1; } },
    { "sys.logRawIdf|log", [](Inputs &i) { i.sys.log_raw_idf = 1; } },
    { "sys.noAdminPassword|web", [](Inputs &i) { i.sys.admin_password_set = false; } },
    { "sys.settingsNoMemory|settings", [](Inputs &i) { i.sys.settings_no_memory = true; } },
    { "sys.listenerMissing|mqtt", [](Inputs &i) { i.sys.listener_missing.add("mqtt"); } },
    { "sys.webServerDown|web", [](Inputs &i) { i.sys.web_server_down = true; } },
    { "sys.timeInvalid|time", [](Inputs &i) { i.time.sntp_valid = false; i.time.uptime_s = 300; } },
    { "storage.unmounted|kept_data", [](Inputs &i) { i.storage.mounted = false; i.storage.fault_name = "kept_data"; } },
    { "storage.formatted|littlefs", [](Inputs &i) { i.storage.formatted = true; } },
    { "storage.fdExhausted|littlefs", [](Inputs &i) { i.storage.fd_exhausted = 2; } },
    { "net.noSocket|mqtt", [](Inputs &i) { i.net.socket_failed.add("mqtt"); } },
    { "net.ethNoPhy|eth", [](Inputs &i) { i.net.eth_present = i.net.eth_no_phy = i.net.eth_unstable = true; } },
    { "net.ethUnstable|eth", [](Inputs &i) { i.net.eth_present = i.net.eth_unstable = true; } },
    { "net.ethNoLink|eth",
      [](Inputs &i) { i.net.eth_present = i.net.eth_uplink = true; i.net.eth_state = net_uplink::LinkState::Down; } },
    { "net.ethNoIp|eth",
      [](Inputs &i) { i.net.eth_present = i.net.eth_uplink = true; i.net.eth_state = net_uplink::LinkState::NoIp; } },
    { "net.ipConfigError|net", [](Inputs &i) { i.net.ip_config_error = 3; } },
    { "portal.rejected|portal", [](Inputs &i) { i.portal = { true, true, State::Rejected }; } },
    { "portal.error|portal", [](Inputs &i) { i.portal = { true, true, State::Error }; } },
    { "portal.badSlug|portal", [](Inputs &i) { i.portal = { true, true, State::BadSlug }; } },
    { "portal.badAddress|portal", [](Inputs &i) { i.portal = { true, true, State::BadAddress }; } },
    { "display.dead|display", [](Inputs &i) { i.display.state = DisplayState::Failed; } },
    { "display.touchDead|touch",
      [](Inputs &i) { i.display.state = DisplayState::Ok; i.display.has_touch = true; i.display.hw_touch = false; } },
    { "display.uiDead|ui", [](Inputs &i) { i.display.state = DisplayState::Ok; i.display.hw_ui = false; } },
    { "display.uiMemoryLow|ui", [](Inputs &i) { i.display.state = DisplayState::Ok; i.display.ui_memory_low = true; } },
    { "display.switchLate|display", [](Inputs &i) { i.display.switch_late = 1; } },
    { "display.assetsMissing|assets",
      [](Inputs &i) { i.display.assets_present = true; i.display.assets_unchecked = false; } },
    { "display.skinBgFailed|wood", [](Inputs &i) {
       i.display.skin = "wood";
       i.display.skin_error = i.display.skin_failed = true;
     } },
    { "display.spNoMemory|smartpanel_screen", [](Inputs &i) { i.display.sp_no_memory = true; } },
    { "board.imageMismatch|chip_mismatch", [](Inputs &i) {
       i.board.checks.results[0] = { board_model::CheckId::ChipMismatch, board_model::CheckLevel::Error, nullptr };
       i.board.checks.count = 1;
     } },
    { "board.flashLarger|flash_larger_than_variant", [](Inputs &i) {
       i.board.checks.results[0] = { board_model::CheckId::FlashLargerThanVariant, board_model::CheckLevel::Warn,
                                     nullptr };
       i.board.checks.count = 1;
     } },
    { "board.limitNearFull|sensors", [](Inputs &i) {
       i.board.limits[0] = { "sensors", 17, 20, false };
       i.board.limit_count = 1;
     } },
    { "board.i2cDead|i2c", [](Inputs &i) { i.board.has_i2c = true; i.board.i2c = false; } },
    { "board.expanderDead|ch422g", [](Inputs &i) { i.board.has_expander = true; i.board.expander = false; } },
    { "board.rtcDead|rtc", [](Inputs &i) { i.board.has_rtc = true; i.board.rtc = false; } },
    { "board.rtcInvalid|rtc", [](Inputs &i) { i.time.rtc_present = i.time.rtc_working = true; } },
    { "board.oledDead|oled", [](Inputs &i) { i.board.has_oled = true; i.board.oled = false; } },
    { "board.oledNoMemory|oled", [](Inputs &i) { i.board.oled_failed = true; } },
  };
}

// The verdict of `in`.
faults::HealthVerdict verdict(const Inputs &in)
{
  return faults::evaluate_health(in);
}

} // namespace

// Nothing to reset: every test builds its inputs.
void setUp() {}
// Nothing to clean up.
void tearDown() {}

// Healthy inputs: no instance, verdict ready with an empty reason.
void test_healthy_has_nothing()
{
  TEST_ASSERT_EQUAL_UINT32(0, run(healthy()).size());
  const faults::HealthVerdict v = verdict(healthy());
  TEST_ASSERT_TRUE(v.worst == Severity::Ok);
  TEST_ASSERT_EQUAL_STRING("", v.reason);
}

// Every O1 code on alone (exactly that instance), and off again with the healthy inputs.
void test_every_o1_code_on_and_off()
{
  for (const Case &c : o1_cases())
  {
    Inputs in = healthy();
    c.set(in);
    const std::vector<std::string> got = run(in);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(1, got.size(), c.want);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(c.want, got[0].c_str(), c.want);
  }
  TEST_ASSERT_EQUAL_UINT32(50, o1_cases().size()); // sys 20, storage 3, net 6, portal 4, display 8, board 9
}

// D16: the time is invalid only from the grace time on (299 no, 300 and 301 yes), not with a valid RTC time.
void test_time_grace()
{
  faults::TimeInputs t;
  t.grace_s = 300;
  t.uptime_s = 299;
  TEST_ASSERT_FALSE(faults::time_invalid(t));
  t.uptime_s = 300;
  TEST_ASSERT_TRUE(faults::time_invalid(t));
  t.uptime_s = 301;
  TEST_ASSERT_TRUE(faults::time_invalid(t));
  t.rtc_present = t.rtc_working = t.rtc_time_valid = true;
  TEST_ASSERT_FALSE(faults::time_invalid(t));
  TEST_ASSERT_FALSE(faults::rtc_invalid(t));
  t.rtc_time_valid = false;
  TEST_ASSERT_FALSE(faults::rtc_invalid(t));
  t.sntp_valid = true;
  TEST_ASSERT_TRUE(faults::rtc_invalid(t));
}

// Limit ratio: 849 per mille no, 850 yes, fixed set never, no maximum never.
void test_limit_ratio()
{
  TEST_ASSERT_FALSE(faults::limit_near_full({ "x", 849, 1000, false }, 850));
  TEST_ASSERT_TRUE(faults::limit_near_full({ "x", 850, 1000, false }, 850));
  TEST_ASSERT_FALSE(faults::limit_near_full({ "modules", 1000, 1000, true }, 850));
  TEST_ASSERT_FALSE(faults::limit_near_full({ "x", 0, 0, false }, 850));
}

// Ethernet without link: the instance keeps its first-seen time while it lasts (replaces the page timer).
void test_eth_since()
{
  Inputs in = healthy();
  in.net.eth_present = in.net.eth_uplink = true;
  in.net.eth_state = net_uplink::LinkState::Down;
  std::array<faults::Entry, 4> table{};
  faults::Tracker t(table, 2);
  t.begin(5000);
  faults::evaluate(in, t);
  t.end();
  t.begin(65000);
  faults::evaluate(in, t);
  t.end();
  TEST_ASSERT_EQUAL_UINT8(faults::code("net.ethNoLink"), t.entries()[0].code);
  TEST_ASSERT_EQUAL_UINT32(5000, t.entries()[0].first_seen_ms);
  in.net.eth_state = net_uplink::LinkState::Up;
  in.net.eth_has_ip = true;
  TEST_ASSERT_FALSE(faults::eth_no_link(in.net));
  TEST_ASSERT_FALSE(faults::eth_no_ip(in.net));
  in.net.eth_has_ip = false;
  TEST_ASSERT_TRUE(faults::eth_no_ip(in.net));
}

// Health codes of the CLU emulation per ready issue (the other inputs healthy), with the input that picks one of two
// codes.
void test_clu_health_codes()
{
  using grenton::task_loop::ReadyIssue;
  const std::pair<ReadyIssue, const char *> rows[] = {
    { ReadyIssue::Off, "clu.noSecretKey|clu" },     { ReadyIssue::NotRunning, "clu.notRunning|clu" },
    { ReadyIssue::Emergency, "clu.emergency|clu" }, { ReadyIssue::NoProject, "clu.noProject|clu" },
    { ReadyIssue::NoUdp, "clu.notListening|udp1234" }, { ReadyIssue::KeyStore, "clu.keyStoreFailed|clu" },
  };
  for (const auto &[issue, want] : rows)
  {
    Inputs in = healthy();
    in.clu.present = true;
    in.clu.issue = issue;
    const auto got = run(in);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(1, got.size(), want);
    TEST_ASSERT_EQUAL_STRING(want, got[0].c_str());
  }
  Inputs in = healthy();
  in.clu = { true, ReadyIssue::Off, false, false };
  TEST_ASSERT_EQUAL_STRING("clu.noFactory|clu", run(in)[0].c_str());
  in.clu = { true, ReadyIssue::Emergency, true, true };
  TEST_ASSERT_EQUAL_STRING("clu.projectReadError|clu", run(in)[0].c_str());
  in.clu.present = false;
  TEST_ASSERT_EQUAL_UINT32(0, run(in).size());
}

// Health codes of the plugins and the TF-Bus module.
void test_plugin_tfbus_health_codes()
{
  Inputs in = healthy();
  in.plugins.present = in.plugins.not_started = true;
  TEST_ASSERT_EQUAL_STRING("plugin.esp32Config|esp32", run(in)[0].c_str());
  in = healthy();
  in.plugins.present = in.plugins.mqtt_present = in.plugins.mqtt_err = true;
  TEST_ASSERT_EQUAL_STRING("mqtt.noBroker|mqtt", run(in)[0].c_str());
  in.plugins.mqtt_settings_invalid = true;
  TEST_ASSERT_EQUAL_STRING("mqtt.settingsInvalid|mqtt", run(in)[0].c_str());
  in = healthy();
  in.plugins.present = in.plugins.onewire_present = in.plugins.onewire_err = true;
  TEST_ASSERT_EQUAL_STRING("onewire.busDead|onewire", run(in)[0].c_str());
  in = healthy();
  in.plugins.present = true;
  in.plugins.rs485_ok = false;
  TEST_ASSERT_EQUAL_STRING("rs485.busDead|rs485", run(in)[0].c_str());
  const std::pair<faults::TfbusFault, const char *> rows[] = {
    { faults::TfbusFault::NotStarted, "tfbus.notStarted|tfbus" },
    { faults::TfbusFault::UartFailed, "tfbus.uartFailed|tfbus" },
    { faults::TfbusFault::NoMemory, "tfbus.noMemory|tfbus" },
    { faults::TfbusFault::GuardTripped, "tfbus.guardTripped|tfbus" },
    { faults::TfbusFault::ScreenNoSnapshot, "tfbus.screenNoSnapshot|tfbus" },
  };
  for (const auto &[kind, want] : rows)
  {
    in = healthy();
    in.tfbus = { true, kind, "TF-Bus: x" };
    TEST_ASSERT_EQUAL_STRING(want, run(in)[0].c_str());
  }
  in.tfbus.present = false;
  TEST_ASSERT_EQUAL_UINT32(0, run(in).size());
}

// Every /health/ready reason as a whole string with its severity (the 26 rows of the 1.20.1 checks plus firmware).
void test_every_health_reason()
{
  using grenton::task_loop::ReadyIssue;
  const std::vector<std::tuple<std::function<void(Inputs &)>, Severity, const char *>> rows = {
    { [](Inputs &i) { i.display.state = DisplayState::Ok; i.display.hw_display = false; }, Severity::Critical,
      "display: wyświetlacz nie działa" },
    { [](Inputs &i) { i.display.state = DisplayState::Ok; i.display.hw_touch = false; }, Severity::Critical,
      "touch: panel dotykowy nie odpowiada" },
    { [](Inputs &i) { i.sys.safe_mode = true; }, Severity::Degraded,
      "safe_mode: tryb awaryjny po serii awarii – część funkcji wyłączona" },
    { [](Inputs &i) { i.sys.heap_low = true; }, Severity::Degraded, "memory: mało wolnej pamięci wewnętrznej" },
    { [](Inputs &i) { i.sys.stack_low = true; }, Severity::Degraded, "stack: zadanie ma mało wolnego stosu" },
    { [](Inputs &i) { i.sys.admin_password_set = false; }, Severity::Degraded, "auth: brak hasła administratora" },
    { [](Inputs &i) { i.sys.ota_pending = true; }, Severity::Degraded,
      "firmware: nowa wersja czeka na potwierdzenie" },
    { [](Inputs &i) { i.plugins.present = i.plugins.not_started = true; }, Severity::Degraded,
      "plugins: wtyczka nie wystartowała – konfiguracja odrzucona" },
    { [](Inputs &i) { i.plugins.present = i.plugins.mqtt_present = i.plugins.mqtt_err = true; }, Severity::Degraded,
      "mqtt: brak połączenia z brokerem" },
    { [](Inputs &i) { i.plugins.present = i.plugins.onewire_present = i.plugins.onewire_err = true; },
      Severity::Degraded, "onewire: magistrala 1-Wire nie działa" },
    { [](Inputs &i) { i.plugins.present = true; i.plugins.rs485_ok = false; }, Severity::Degraded,
      "rs485: magistrala RS485 nie działa" },
    { [](Inputs &i) { i.plugins.present = true; i.clu.issue = ReadyIssue::Off; }, Severity::Degraded,
      "clu: integracja wyłączona – brak stałych fabrycznych albo Secret Key" },
    { [](Inputs &i) { i.plugins.present = true; i.clu.issue = ReadyIssue::NotRunning; }, Severity::Degraded,
      "clu: zadanie emulacji CLU nie działa" },
    { [](Inputs &i) { i.plugins.present = true; i.clu.issue = ReadyIssue::Emergency; }, Severity::Degraded,
      "clu: skrypt awaryjny CLU (błąd ładowania)" },
    { [](Inputs &i) { i.plugins.present = true; i.clu.issue = ReadyIssue::NoProject; }, Severity::Degraded,
      "clu: żaden projekt ani skrypt awaryjny nie działa" },
    { [](Inputs &i) { i.plugins.present = true; i.clu.issue = ReadyIssue::NoUdp; }, Severity::Degraded,
      "clu: gniazdo UDP protokołu CLU nie działa" },
    { [](Inputs &i) { i.plugins.present = true; i.clu.issue = ReadyIssue::KeyStore; }, Severity::Degraded,
      "clu: zapis klucza projektu nieudany" },
    { [](Inputs &i) {
       i.board.checks.results[0] = { board_model::CheckId::ChipMismatch, board_model::CheckLevel::Error, nullptr };
       i.board.checks.count = 1;
     },
      Severity::Degraded, "board: obraz nie pasuje do płytki (pamięć flash, partycje albo układ)" },
    { [](Inputs &i) { i.storage.mounted = false; i.storage.fault_name = "kept_data"; }, Severity::Degraded,
      "storage: pamięć plików niedostępna (kept_data)" },
    { [](Inputs &i) { i.sys.nvs_erased = true; }, Severity::Degraded, "nvs: ustawienia skasowane przy starcie" },
    { [](Inputs &i) { i.board.has_i2c = true; i.board.i2c = false; }, Severity::Degraded,
      "i2c: magistrala I2C płytki nie działa" },
    { [](Inputs &i) { i.board.has_expander = true; i.board.expander = false; }, Severity::Degraded,
      "expander: ekspander CH422G nie odpowiada" },
    { [](Inputs &i) { i.board.has_rtc = true; i.board.rtc = false; }, Severity::Degraded,
      "rtc: zegar RTC płytki nie odpowiada" },
    { [](Inputs &i) { i.board.has_oled = true; i.board.oled = false; }, Severity::Degraded,
      "oled: wyświetlacz OLED nie odpowiada" },
    { [](Inputs &i) { i.board.oled_failed = true; }, Severity::Degraded,
      "oled: ekran serwisowy wyłączony – brak pamięci" },
    { [](Inputs &i) { i.tfbus = { true, faults::TfbusFault::UartFailed, "TF-Bus: UART nie wystartował" }; },
      Severity::Degraded, "TF-Bus: UART nie wystartował" },
  };
  TEST_ASSERT_EQUAL_UINT32(26, rows.size());
  for (const auto &[set, sev, want] : rows)
  {
    Inputs in = healthy();
    set(in);
    const faults::HealthVerdict v = verdict(in);
    TEST_ASSERT_EQUAL_STRING(want, v.reason);
    TEST_ASSERT_TRUE_MESSAGE(v.worst == sev, want);
  }
}

// Critical beats an earlier degraded reason; at equal severity the first check in order wins (memory before auth).
void test_reason_order()
{
  Inputs in = healthy();
  in.sys.admin_password_set = false;
  in.sys.heap_low = true;
  TEST_ASSERT_EQUAL_STRING("memory: mało wolnej pamięci wewnętrznej", verdict(in).reason);
  in.display.state = DisplayState::Ok;
  in.display.hw_touch = false;
  const faults::HealthVerdict v = verdict(in);
  TEST_ASSERT_TRUE(v.worst == Severity::Critical);
  TEST_ASSERT_EQUAL_STRING("touch: panel dotykowy nie odpowiada", v.reason);
}

// Checks object: the always-present keys, the image-dependent ones only when they apply, results per check.
void test_checks_object()
{
  Inputs in = healthy();
  faults::HealthVerdict v = verdict(in);
  for (const Check c : { Check::Display, Check::Touch, Check::SafeMode, Check::Memory, Check::Stack, Check::Auth,
                         Check::Firmware, Check::Board, Check::Storage, Check::Nvs, Check::Rtc, Check::Oled })
  {
    TEST_ASSERT_TRUE_MESSAGE(v.has(c) && v.passed(c), faults::check_key(c));
  }
  for (const Check c : { Check::Plugins, Check::Mqtt, Check::Onewire, Check::Rs485, Check::Clu, Check::I2c,
                         Check::Expander, Check::Tfbus })
  {
    TEST_ASSERT_FALSE_MESSAGE(v.has(c), faults::check_key(c));
  }
  in.plugins.present = in.plugins.degraded = true;
  in.board.has_i2c = true;
  in.board.oled_failed = true;
  in.display.state = DisplayState::Ok;
  in.display.ui_disabled = true;
  in.display.hw_display = false;
  v = verdict(in);
  TEST_ASSERT_TRUE(v.has(Check::Plugins) && !v.passed(Check::Plugins));
  TEST_ASSERT_TRUE(v.has(Check::Rs485) && v.passed(Check::Clu) && v.passed(Check::I2c));
  TEST_ASSERT_FALSE(v.passed(Check::Oled));
  TEST_ASSERT_TRUE(v.passed(Check::Display));
  TEST_ASSERT_EQUAL_STRING("firmware_confirmed", faults::check_key(Check::Firmware));
  TEST_ASSERT_EQUAL_STRING("?", faults::check_key(Check::Count));
}

// Not faults: OTA waiting, assets updating, portal not found; touch absent on a board without the touch feature.
void test_not_faults()
{
  Inputs in = healthy();
  in.sys.ota_pending = true;
  in.display.assets_present = true;
  in.display.assets_unchecked = false;
  in.display.assets_updating = true;
  in.portal = { true, true, portal_reg::State::NotFound };
  TEST_ASSERT_EQUAL_UINT32(0, run(in).size());
  in.portal = { true, false, portal_reg::State::Rejected };
  TEST_ASSERT_EQUAL_UINT32(0, run(in).size());
  in = healthy();
  in.display.state = DisplayState::Failed;
  in.display.ui_disabled = true;
  TEST_ASSERT_EQUAL_UINT32(0, run(in).size());
}

// A stored core dump is sys.coredump only when this device's own image wrote it (Z-997); a foreign one alone is none.
void test_coredump_foreign_no_fault()
{
  Inputs in = healthy();
  in.sys.coredump = true;
  in.sys.coredump_foreign = true;
  TEST_ASSERT_EQUAL_UINT32(0, run(in).size());
  in.sys.coredump_foreign = false;
  const auto got = run(in);
  TEST_ASSERT_EQUAL_UINT32(1, got.size());
  TEST_ASSERT_EQUAL_STRING("sys.coredump|coredump", got[0].c_str());
  in.sys.coredump = false;
  in.sys.coredump_foreign = true;
  TEST_ASSERT_EQUAL_UINT32(0, run(in).size());
}

// A name list keeps kMaxNames names and counts the further ones; the evaluator hands them on as the rest of the code.
void test_names_extra_rest()
{
  Inputs in = healthy();
  const char *names[] = { "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7", "t8", "t9" };
  for (const char *n : names)
  {
    in.sys.low_stack.add(n);
  }
  TEST_ASSERT_EQUAL_UINT8(faults::kMaxNames, in.sys.low_stack.count);
  TEST_ASSERT_EQUAL_UINT16(2, in.sys.low_stack.extra);
  const auto got = run(in);
  TEST_ASSERT_EQUAL_UINT32(9, got.size());
  TEST_ASSERT_EQUAL_STRING("sys.stackLow|t7", got[7].c_str());
  TEST_ASSERT_EQUAL_STRING("sys.stackLow+2", got[8].c_str());
  in.sys.low_stack.extra = 0;
  TEST_ASSERT_EQUAL_UINT32(8, run(in).size());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_healthy_has_nothing);
  RUN_TEST(test_every_o1_code_on_and_off);
  RUN_TEST(test_time_grace);
  RUN_TEST(test_limit_ratio);
  RUN_TEST(test_eth_since);
  RUN_TEST(test_clu_health_codes);
  RUN_TEST(test_plugin_tfbus_health_codes);
  RUN_TEST(test_every_health_reason);
  RUN_TEST(test_reason_order);
  RUN_TEST(test_checks_object);
  RUN_TEST(test_not_faults);
  RUN_TEST(test_names_extra_rest);
  RUN_TEST(test_coredump_foreign_no_fault);
  return UNITY_END();
}
