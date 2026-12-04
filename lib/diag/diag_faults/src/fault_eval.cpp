// Evaluation of the fault model and the /health/ready verdict (fault_eval.h). Pure: any task.

#include "fault_eval.h"

#include <cstdio>
#include <cstring>

#include "fault_catalog.h"
#include "fault_emit.h"

namespace faults
{

namespace
{

using detail::emit;
using detail::emit_names;
using grenton::task_loop::ReadyIssue;
using health_eval::Severity;
using ui_display_state::DisplayState;

// sys: crash escalation, settings, memory, web, log, password, time (the area's rows in catalogue order).
void eval_sys(const SysInputs &s, const TimeInputs &t, Sink &sink)
{
  emit(sink, s.safe_mode && !s.rescue, code("sys.safeMode"), "openclu");
  emit(sink, s.safe_mode && s.rescue, code("sys.rescueMode"), "openclu");
  emit(sink, s.settings_unreadable, code("sys.settingsUnreadable"), "settings");
  emit(sink, s.nvs_erased, code("sys.settingsErased"), "nvs");
  emit(sink, s.nvs_low, code("sys.nvsLow"), "nvs");
  emit(sink, s.fields_reset, code("sys.settingsFieldsReset"), "settings");
  emit(sink, s.crash_restart, code("sys.crashRestart"), "openclu");
  // A dump of another image (factory demo, other product) is no crash of openClu (Z-997).
  emit(sink, s.coredump && !s.coredump_foreign, code("sys.coredump"), "coredump");
  emit(sink, s.heap_low, code("sys.heapLow"), "memory");
  emit_names(sink, s.low_stack, code("sys.stackLow"));
  emit(sink, s.psram_low, code("sys.psramLow"), "psram");
  emit(sink, s.web_reply_nomem > 0, code("sys.webReplyNoMemory"), "web");
  emit(sink, s.web_request_nomem > 0, code("sys.webRequestNoMemory"), "web");
  emit(sink, s.login_locked > 0, code("sys.loginLocked"), "web");
  emit(sink, s.log_raw_idf > 0, code("sys.logRawIdf"), "log");
  emit(sink, !s.admin_password_set, code("sys.noAdminPassword"), "web");
  emit(sink, s.settings_no_memory, code("sys.settingsNoMemory"), "settings");
  emit_names(sink, s.listener_missing, code("sys.listenerMissing"));
  emit(sink, s.web_server_down, code("sys.webServerDown"), "web");
  emit(sink, time_invalid(t), code("sys.timeInvalid"), "time");
}

// storage: the LittleFS partition.
void eval_storage(const StorageInputs &s, Sink &sink)
{
  emit(sink, !s.mounted, code("storage.unmounted"), s.fault_name);
  emit(sink, s.formatted, code("storage.formatted"), "littlefs");
  emit(sink, s.fd_exhausted > 0, code("storage.fdExhausted"), "littlefs");
}

// net: sockets, Ethernet (a missing PHY hides the other Ethernet items, as the page did), address error.
void eval_net(const NetInputs &n, Sink &sink)
{
  emit_names(sink, n.socket_failed, code("net.noSocket"));
  if (n.eth_present)
  {
    emit(sink, n.eth_no_phy, code("net.ethNoPhy"), "eth");
    emit(sink, !n.eth_no_phy && n.eth_unstable, code("net.ethUnstable"), "eth");
    emit(sink, !n.eth_no_phy && eth_no_link(n), code("net.ethNoLink"), "eth");
    emit(sink, !n.eth_no_phy && eth_no_ip(n), code("net.ethNoIp"), "eth");
  }
  emit(sink, n.ip_config_error != 0, code("net.ipConfigError"), "net");
}

// portal: the registration states that are faults (not found, waiting and off are not).
void eval_portal(const PortalInputs &p, Sink &sink)
{
  if (!p.present || !p.read)
  {
    return;
  }
  emit(sink, p.state == portal_reg::State::Rejected, code("portal.rejected"), "portal");
  emit(sink, p.state == portal_reg::State::Error, code("portal.error"), "portal");
  emit(sink, p.state == portal_reg::State::BadSlug, code("portal.badSlug"), "portal");
  emit(sink, p.state == portal_reg::State::BadAddress, code("portal.badAddress"), "portal");
}

// True when the display check of /health/ready fails (screen image, not left out, driver down).
bool health_display_fails(const DisplayInputs &d)
{
  return ui_display_state::ready_check_hw(d.state) && !d.ui_disabled && !d.hw_display;
}

// True when the touch check of /health/ready fails.
bool health_touch_fails(const DisplayInputs &d)
{
  return ui_display_state::ready_check_hw(d.state) && !d.ui_disabled && !d.hw_touch;
}

// True when the assets partition is in a fault state (not checked, ok and an upload in progress are not, D6).
bool assets_missing(const DisplayInputs &d)
{
  return d.assets_present && !d.assets_ok && !d.assets_unchecked && !d.assets_updating;
}

// display: screen, touch, ui, frames, assets, skin, SmartPanel screen memory.
void eval_display(const DisplayInputs &d, Sink &sink)
{
  const bool failed = d.state == DisplayState::Failed && !d.ui_disabled;
  const bool driver = d.state == DisplayState::Ok && !d.hw_display;
  emit(sink, failed || driver || health_display_fails(d), code("display.dead"), "display");
  const bool touch = d.has_touch && d.state != DisplayState::None && !d.hw_touch;
  emit(sink, touch || health_touch_fails(d), code("display.touchDead"), "touch");
  emit(sink, d.state == DisplayState::Ok && !d.hw_ui, code("display.uiDead"), "ui");
  emit(sink, d.state == DisplayState::Ok && d.ui_memory_low, code("display.uiMemoryLow"), "ui");
  emit(sink, d.switch_late > 0, code("display.switchLate"), "display");
  emit(sink, assets_missing(d), code("display.assetsMissing"), "assets");
  const bool skin = d.skin != nullptr && d.skin[0] != '\0' && !d.skin_ready && d.skin_error && d.skin_failed;
  emit(sink, skin, code("display.skinBgFailed"), d.skin);
  emit(sink, d.sp_no_memory, code("display.spNoMemory"), "smartpanel_screen");
}

// board: boot checks (error level = image mismatch, the rest = larger flash), limits, buses and chips, time, OLED.
void eval_board(const BoardInputs &b, const TimeInputs &t, Sink &sink)
{
  for (uint8_t i = 0; i < b.checks.count; ++i)
  {
    const board_model::CheckResult &r = b.checks.results[i];
    const bool error = r.level == board_model::CheckLevel::Error;
    sink.add(error ? code("board.imageMismatch") : code("board.flashLarger"), board_model::check_id_name(r.id));
  }
  for (uint8_t i = 0; i < b.limit_count && i < kMaxLimits; ++i)
  {
    emit(sink, limit_near_full(b.limits[i], b.warn_permille), code("board.limitNearFull"), b.limits[i].key);
  }
  emit(sink, b.has_i2c && !b.i2c, code("board.i2cDead"), "i2c");
  emit(sink, b.has_expander && !b.expander, code("board.expanderDead"), "ch422g");
  emit(sink, b.has_rtc && !b.rtc, code("board.rtcDead"), "rtc");
  emit(sink, rtc_invalid(t), code("board.rtcInvalid"), "rtc");
  emit(sink, b.has_oled && !b.oled, code("board.oledDead"), "oled");
  emit(sink, (!b.has_oled || b.oled) && b.oled_failed, code("board.oledNoMemory"), "oled");
}

// Bit of a check in HealthVerdict::present / ok.
constexpr uint32_t check_bit(Check c)
{
  return 1u << static_cast<uint8_t>(c);
}

// Records check `c` as present with result `ok`; a failure reports `why` (static text) at severity `s`.
void check(HealthVerdict &v, health_eval::Evaluation &ev, Check c, bool ok, Severity s, const char *why)
{
  v.present |= check_bit(c);
  v.ok |= ok ? check_bit(c) : 0u;
  if (!ok)
  {
    ev.report(s, why);
  }
}

// Display, touch and the supervisor checks of /health/ready.
void health_device(const Inputs &in, HealthVerdict &v, health_eval::Evaluation &ev)
{
  const DisplayInputs &d = in.display;
  check(v, ev, Check::Display, !health_display_fails(d), Severity::Critical, "display: wyświetlacz nie działa");
  check(v, ev, Check::Touch, !health_touch_fails(d), Severity::Critical, "touch: panel dotykowy nie odpowiada");
  const SysInputs &s = in.sys;
  check(v, ev, Check::SafeMode, !s.safe_mode, Severity::Degraded,
        "safe_mode: tryb awaryjny po serii awarii – część funkcji wyłączona");
  check(v, ev, Check::Memory, !s.heap_low, Severity::Degraded, "memory: mało wolnej pamięci wewnętrznej");
  check(v, ev, Check::Stack, !s.stack_low, Severity::Degraded, "stack: zadanie ma mało wolnego stosu");
  check(v, ev, Check::Auth, s.admin_password_set, Severity::Degraded, "auth: brak hasła administratora");
  check(v, ev, Check::Firmware, !s.ota_pending, Severity::Degraded, "firmware: nowa wersja czeka na potwierdzenie");
}

// Reason of a CLU ready issue (byte-identical to 1.20.1); nullptr for None.
const char *clu_reason(ReadyIssue issue)
{
  switch (issue)
  {
  case ReadyIssue::Off:
    return "clu: integracja wyłączona – brak stałych fabrycznych albo Secret Key";
  case ReadyIssue::NotRunning:
    return "clu: zadanie emulacji CLU nie działa";
  case ReadyIssue::Emergency:
    return "clu: skrypt awaryjny CLU (błąd ładowania)";
  case ReadyIssue::NoProject:
    return "clu: żaden projekt ani skrypt awaryjny nie działa";
  case ReadyIssue::NoUdp:
    return "clu: gniazdo UDP protokołu CLU nie działa";
  case ReadyIssue::KeyStore:
    return "clu: zapis klucza projektu nieudany";
  case ReadyIssue::None:
    break;
  }
  return nullptr;
}

// Plugin and CLU checks (only with the CLU emulation; mqtt and onewire only with their plugin).
void health_clu(const Inputs &in, HealthVerdict &v, health_eval::Evaluation &ev)
{
  const PluginInputs &p = in.plugins;
  if (!p.present)
  {
    return;
  }
  v.present |= check_bit(Check::Plugins);
  v.ok |= p.degraded ? 0u : check_bit(Check::Plugins);
  if (p.not_started)
  {
    ev.report(Severity::Degraded, "plugins: wtyczka nie wystartowała – konfiguracja odrzucona");
  }
  if (p.mqtt_present)
  {
    check(v, ev, Check::Mqtt, !p.mqtt_err, Severity::Degraded, "mqtt: brak połączenia z brokerem");
  }
  if (p.onewire_present)
  {
    check(v, ev, Check::Onewire, !p.onewire_err, Severity::Degraded, "onewire: magistrala 1-Wire nie działa");
  }
  check(v, ev, Check::Rs485, p.rs485_ok, Severity::Degraded, "rs485: magistrala RS485 nie działa");
  const char *why = clu_reason(in.clu.issue);
  check(v, ev, Check::Clu, why == nullptr, Severity::Degraded, why);
}

// Board, storage, NVS, I2C, expander, RTC, OLED and TF-Bus checks.
void health_board(const Inputs &in, HealthVerdict &v, health_eval::Evaluation &ev)
{
  const BoardInputs &b = in.board;
  check(v, ev, Check::Board, !b.checks.has_error(), Severity::Degraded,
        "board: obraz nie pasuje do płytki (pamięć flash, partycje albo układ)");
  v.present |= check_bit(Check::Storage);
  v.ok |= in.storage.mounted ? check_bit(Check::Storage) : 0u;
  if (!in.storage.mounted)
  {
    // The reason carries the fault name (Z-870), e.g. "kept_data": files kept, not formatted.
    ev.report_fmt(Severity::Degraded, "storage: pamięć plików niedostępna (%s)", in.storage.fault_name);
  }
  check(v, ev, Check::Nvs, !in.sys.nvs_erased, Severity::Degraded, "nvs: ustawienia skasowane przy starcie");
  if (b.has_i2c)
  {
    check(v, ev, Check::I2c, b.i2c, Severity::Degraded, "i2c: magistrala I2C płytki nie działa");
  }
  if (b.has_expander)
  {
    check(v, ev, Check::Expander, b.expander, Severity::Degraded, "expander: ekspander CH422G nie odpowiada");
  }
  check(v, ev, Check::Rtc, !b.has_rtc || b.rtc, Severity::Degraded, "rtc: zegar RTC płytki nie odpowiada");
  const bool answers = !b.has_oled || b.oled;
  check(v, ev, Check::Oled, answers, Severity::Degraded, "oled: wyświetlacz OLED nie odpowiada");
  if (answers && b.oled_failed)
  {
    v.ok &= ~check_bit(Check::Oled);
    ev.report(Severity::Degraded, "oled: ekran serwisowy wyłączony – brak pamięci");
  }
  if (in.tfbus.present)
  {
    check(v, ev, Check::Tfbus, in.tfbus.kind == TfbusFault::None, Severity::Degraded, in.tfbus.reason);
  }
}

} // namespace

// See fault_eval.h.
void Names::add(const char *n)
{
  if (n != nullptr && count < kMaxNames)
  {
    name[count++] = n;
  }
  else if (extra < UINT16_MAX)
  {
    ++extra;
  }
}

// See fault_eval.h.
bool time_invalid(const TimeInputs &t)
{
  const bool rtc_ok = t.rtc_present && t.rtc_working && t.rtc_time_valid;
  return !rtc_ok && !t.sntp_valid && t.uptime_s >= t.grace_s;
}

// See fault_eval.h.
bool rtc_invalid(const TimeInputs &t)
{
  return t.rtc_present && t.rtc_working && !t.rtc_time_valid && t.sntp_valid;
}

// See fault_eval.h.
bool limit_near_full(const LimitUse &l, uint16_t permille)
{
  return l.max > 0 && !l.fixed && static_cast<uint64_t>(l.used) * 1000u >= static_cast<uint64_t>(l.max) * permille;
}

// See fault_eval.h.
bool eth_no_link(const NetInputs &n)
{
  return n.eth_uplink && n.eth_state == net_uplink::LinkState::Down;
}

// See fault_eval.h.
bool eth_no_ip(const NetInputs &n)
{
  using net_uplink::LinkState;
  return n.eth_uplink && (n.eth_state == LinkState::NoIp || (n.eth_state == LinkState::Up && !n.eth_has_ip));
}

// See fault_eval.h.
void evaluate(const Inputs &in, Sink &sink)
{
  eval_sys(in.sys, in.time, sink);
  eval_storage(in.storage, sink);
  eval_net(in.net, sink);
  eval_portal(in.portal, sink);
  eval_display(in.display, sink);
  eval_board(in.board, in.time, sink);
  evaluate_clu(in.clu, sink);
  evaluate_bus(in.plugins, sink);
  evaluate_gate(in.tfbus, in.gate, sink);
}

// See fault_eval.h.
const char *check_key(Check c)
{
  static constexpr const char *kKeys[] = { "display", "touch",   "safe_mode", "memory", "stack", "auth",
                                           "firmware_confirmed", "plugins", "mqtt", "onewire", "rs485", "clu",
                                           "board",   "storage", "nvs",       "i2c",    "expander", "rtc", "oled",
                                           "tfbus" };
  static_assert(std::size(kKeys) == static_cast<std::size_t>(Check::Count));
  const auto i = static_cast<std::size_t>(c);
  return i < std::size(kKeys) ? kKeys[i] : "?";
}

// See fault_eval.h.
bool HealthVerdict::has(Check c) const
{
  return (present & check_bit(c)) != 0;
}

// See fault_eval.h.
bool HealthVerdict::passed(Check c) const
{
  return (ok & check_bit(c)) != 0;
}

// See fault_eval.h.
HealthVerdict evaluate_health(const Inputs &in)
{
  HealthVerdict v;
  health_eval::Evaluation ev;
  health_device(in, v, ev);
  health_clu(in, v, ev);
  health_board(in, v, ev);
  v.worst = ev.worst;
  std::snprintf(v.reason, sizeof v.reason, "%s", ev.reason);
  return v;
}

} // namespace faults
