// Main screen of the panel: the status bar and the tabs Start, Grenton, Diagnostyka and System.
// Builds the widgets once and refreshes their texts from the module snapshots every
// cfg::kUiStatusRefreshMs.  ui task only (LVGL); actions go to the modules through their APIs.

#include "ui/service/main_screen.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <lvgl.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/boot_marker/boot_marker.h"
#include "core/build_info.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/psram.h"
#include "settings_model.h"
#include "status_text.h"
#include "core/supervisor.h"
#include "diag/selftest.h"
#include "net/net.h"
#include "power/power_manager.h"
#include "tfbus/tfbus.h"
#include "ui/lv_port_mem.h"
#include "ui/service/grenton_status.h"
#include "ui/service/tfbus_status.h"
#include "ui/service/test_overlays.h"
#include "ui/smartpanel/smartpanel_screen.h"
#include "ui/smartpanel/background.h"
#include "ui/theme.h"
#include "ui_display_state.h"
#include "wifi_scan_list.h"
#include "core/uptime.h"
#include "ui/service/label_text.h"

namespace ui::service
{

namespace
{

constexpr const char *kTag = "ui";

// The ui task's settings copy (Z-933, U-10): one block in PSRAM instead of a whole Settings (about 1.1 KB) on the ui
// stack at every refresh.  Refreshed from config_store only after a save (settings_changed(), called by the ui
// settings listener).  Written and read by the ui task only; the flag is set by any task.
psram::Array<settings::Settings> s_cfg;
std::atomic<bool> s_cfg_dirty{true};
bool s_cfg_alloc_logged = false;

constexpr const char *kDays[] = {"niedziela", "poniedziałek", "wtorek", "środa", "czwartek", "piątek", "sobota"};
constexpr const char *kMonths[] = {"stycznia", "lutego",   "marca",    "kwietnia", "maja",      "czerwca",
                                   "lipca",    "sierpnia", "września", "października", "listopada", "grudnia"};

constexpr uint8_t kSignalBars = 4;
constexpr int32_t kSignalBarWidth = 4;
constexpr int32_t kSignalBarStep = 4; // przyrost wysokości kolejnego paska [px]
constexpr const char *kSignalNames[kSignalBars + 1] = {"bardzo słaby", "słaby", "średni", "dobry", "bardzo dobry"};

struct Widgets
{
  // pasek stanu
  lv_obj_t *bar_host;
  lv_obj_t *bar_clock;
  lv_obj_t *bar_net;
  lv_obj_t *bar_level[4]; // paski siły sygnału Wi-Fi
  // Start
  lv_obj_t *clock;
  lv_obj_t *date;
  lv_obj_t *net_card;
  lv_obj_t *ap_button; // „Uruchom punkt dostępowy” on the network card (operator decision 2026-10-15)
  lv_obj_t *power_card;
  // Diagnostyka
  lv_obj_t *diag_result;
  // System
  lv_obj_t *sys_info;
  lv_obj_t *ip_mode_dd;
} w{};


// Creates a card with a muted title and one wrapping body label (returned in `body`).
lv_obj_t *make_card(lv_obj_t *parent, const char *title, lv_obj_t **body)
{
  lv_obj_t *card = lv_obj_create(parent);
  lv_obj_set_style_bg_color(card, theme::surface(), 0);
  lv_obj_set_style_radius(card, theme::kRadius, 0);
  lv_obj_set_style_border_width(card, 0, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(card, theme::kCardRowGap, 0);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *t = lv_label_create(card);
  lv_obj_set_style_text_color(t, theme::text_muted(), 0);
  lv_obj_set_style_text_font(t, theme::font_small(), 0);
  lv_label_set_text(t, title);

  *body = lv_label_create(card);
  lv_label_set_long_mode(*body, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(*body, LV_PCT(100));
  lv_label_set_text(*body, "–");
  return card;
}

// Creates a full-width button with a centred label that calls `cb` on click.
lv_obj_t *make_button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, lv_color_t color)
{
  lv_obj_t *btn = lv_button_create(parent);
  lv_obj_set_size(btn, LV_PCT(100), 64);
  lv_obj_set_style_bg_color(btn, color, 0);
  lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *label = lv_label_create(btn);
  lv_label_set_text(label, text);
  lv_obj_center(label);
  return btn;
}

// ---------------- akcje ----------------

// „Uruchom punkt dostępowy”: asks the net task to start the configuration AP now instead of after
// cfg::kWifiApFallbackMs.  ui task (LVGL event).
void on_start_ap(lv_event_t *)
{
  net::request_config_ap();
}

// Room for the self-test result text: a header line and one line per check (name and detail).
constexpr size_t kSelftestTextMax = 1200;

// Work memory of the screen self-test: the report (about 1.3 KB) and its text do not fit the few
// hundred bytes of the ui stack a function may take, so they live in PSRAM, allocated on first use.
struct SelftestWork
{
  diag::Report report;
  char text[kSelftestTextMax];
};
SelftestWork *s_selftest = nullptr;

// "Autotest" button (ui task, about 0.5 s, CLAUDE.md §8): runs the self-test and shows every check
// with a mark; without memory for the work area it says so in the result label.
void on_selftest(lv_event_t *)
{
  if (s_selftest == nullptr)
  {
    s_selftest = static_cast<SelftestWork *>(psram::allocate(sizeof(SelftestWork), "ui selftest", kTag));
    if (s_selftest == nullptr)
    {
      LOGE(kTag, "no memory for the screen self-test");
      lv_label_set_text(w.diag_result, "Brak pamięci na autotest – uruchom go ze strony WWW.");
      return;
    }
  }
  diag::Report &report = *new (&s_selftest->report) diag::Report();
  supervisor::mark(supervisor::Task::Ui, supervisor::Stage::UiSelftest);
  diag::run(report);
  supervisor::mark(supervisor::Task::Ui, supervisor::Stage::UiRender);

  char *text = s_selftest->text;
  size_t n = static_cast<size_t>(snprintf(text, kSelftestTextMax, "Wynik: %s (%lu ms)\n",
                                          report.overall == diag::Result::Pass   ? "OK"
                                          : report.overall == diag::Result::Warn ? "OSTRZEŻENIA"
                                                                                 : "BŁĘDY",
                                          static_cast<unsigned long>(report.duration_ms)));
  for (size_t i = 0; i < report.count && n < kSelftestTextMax; ++i)
  {
    const diag::Check &c = report.checks[i];
    const char *mark = c.result == diag::Result::Pass   ? LV_SYMBOL_OK
                       : c.result == diag::Result::Warn ? LV_SYMBOL_WARNING
                                                        : LV_SYMBOL_CLOSE;
    n += static_cast<size_t>(snprintf(text + n, kSelftestTextMax - n, "%s %s: %s\n", mark, c.name, c.detail));
  }
  lv_label_set_text(w.diag_result, text);
}

// Creates a muted title and a full-width dropdown with static `options` that calls `cb` on change.
void make_dropdown(lv_obj_t *parent, const char *title, const char *options, lv_event_cb_t cb)
{
  lv_obj_t *t = lv_label_create(parent);
  lv_obj_set_style_text_font(t, theme::font_small(), 0);
  lv_obj_set_style_text_color(t, theme::text_muted(), 0);
  lv_label_set_text(t, title);
  lv_obj_t *dd = lv_dropdown_create(parent);
  lv_obj_set_width(dd, LV_PCT(100));
  lv_dropdown_set_options_static(dd, options);
  lv_obj_add_event_cb(dd, cb, LV_EVENT_VALUE_CHANGED, nullptr);
}

// Opens the colour test overlay.
void on_color_test(lv_event_t *)
{
  show_color_test();
}

// Opens the touch test overlay.
void on_touch_test(lv_event_t *)
{
  show_touch_test();
}

// Confirmed restart: closes the dialog and restarts through the supervisor after a short delay.  The close is async:
// the handler runs in an event of the dialog's own button, which a synchronous close would delete under it (UI-6).
void on_confirmed_restart(lv_event_t *e)
{
  lv_msgbox_close_async(static_cast<lv_obj_t *>(lv_event_get_user_data(e)));
  supervisor::restart_later(supervisor::RestartReason::User, 300);
}

// Shows a dialog with `text`, a `yes` button calling `on_yes` and "Anuluj".
void confirm(const char *title, const char *text, const char *yes, lv_event_cb_t on_yes)
{
  lv_obj_t *mb = lv_msgbox_create(nullptr);
  lv_msgbox_add_title(mb, title);
  lv_msgbox_add_text(mb, text);
  lv_obj_t *btn_yes = lv_msgbox_add_footer_button(mb, yes);
  lv_obj_add_event_cb(btn_yes, on_yes, LV_EVENT_CLICKED, mb);
  lv_obj_t *btn_no = lv_msgbox_add_footer_button(mb, "Anuluj");
  // "Anuluj": closes the dialog (its object is the user data) and does nothing else; async, because the button that
  // runs this event belongs to the dialog (UI-6).
  lv_obj_add_event_cb(
      btn_no, [](lv_event_t *e) { lv_msgbox_close_async(static_cast<lv_obj_t *>(lv_event_get_user_data(e))); },
      LV_EVENT_CLICKED, mb);
}

// Asks for confirmation of a restart.
void on_restart(lv_event_t *)
{
  confirm("Ponowne uruchomienie", "Uruchomić openClu ponownie?", "Uruchom", on_confirmed_restart);
}

// Address mode dropdown options; the indices are those of settings::evaluate_ip_mode_choice(): 0 = CLU,
// 1 = Static.
constexpr const char *kIpModeOptions = "CLU\nSta\xc5\x82\x79";
constexpr uint32_t kIpModeCount = 2;

uint32_t s_pending_ip_mode_idx = 0;
bool s_ip_mode_confirm_open = false;
// Value of s_last_displayed_ip_mode before a new dropdown showed anything.
constexpr uint32_t kIpModeNotShown = 0xffffffffu;
uint32_t s_last_displayed_ip_mode = kIpModeNotShown;
// Value of s_signal_shown before new signal bars showed a level.
constexpr int kSignalNotShown = -2;
// Signal level the bars show now (refresh_signal changes styles only on change).  ui task.
int s_signal_shown = kSignalNotShown;

// Forgets what the previous service view showed, so the new widgets get the dropdown and bar state at once.  ui task.
void reset_view_caches()
{
  s_last_displayed_ip_mode = kIpModeNotShown;
  s_signal_shown = kSignalNotShown;
}
// Open IP-mode confirmation on lv_layer_top (it outlives a screen clean); nullptr when none.  ui task.
lv_obj_t *s_ip_mode_box = nullptr;

// Index in kIpModeOptions of an ip_mode setting value ("static" -> 1, anything else -> Grenton).
uint32_t ip_mode_to_index(const char *mode)
{
  return std::strcmp(mode, "static") == 0 ? 1 : 0;
}

// Closes the open IP-mode confirmation when the service view is torn down (called from main_refresh, not from the
// dialog's own event, so a synchronous close is safe).  ui task.
void close_ip_mode_dialog()
{
  if (s_ip_mode_box != nullptr)
  {
    lv_msgbox_close(s_ip_mode_box);
    s_ip_mode_box = nullptr;
  }
  s_ip_mode_confirm_open = false;
}

// Cancelled address mode change: closes the dialog (async: it is deleted from its own event) and shows the saved
// mode again when the dropdown still exists.  ui task.
void on_cancel_ip_mode(lv_event_t *e)
{
  s_ip_mode_confirm_open = false;
  s_ip_mode_box = nullptr;
  lv_msgbox_close_async(static_cast<lv_obj_t *>(lv_event_get_user_data(e)));
  const settings::Settings *s = ui_settings();
  if (w.ip_mode_dd == nullptr || s == nullptr)
  {
    return;
  }
  s_last_displayed_ip_mode = ip_mode_to_index(s->ip_mode);
  lv_dropdown_set_selected(w.ip_mode_dd, s_last_displayed_ip_mode);
}

// Confirmed address mode change: saves it through config_store (logs the save time); a refused
// value is explained and the dropdown (when it still exists) returns to the saved mode.  The dialog is closed async
// because it is deleted from its own event.  ui task.
void on_confirmed_ip_mode(lv_event_t *e)
{
  s_ip_mode_confirm_open = false;
  s_ip_mode_box = nullptr;
  lv_msgbox_close_async(static_cast<lv_obj_t *>(lv_event_get_user_data(e)));
  const settings::Settings *current = ui_settings();
  if (s_pending_ip_mode_idx >= kIpModeCount || current == nullptr)
  {
    return;
  }
  const settings::IpModeDecision decision = settings::evaluate_ip_mode_choice(s_pending_ip_mode_idx, *current);
  JsonDocument patch(psram::json());
  patch["ip_mode"] = decision.mode;
  // Choosing „Grenton” drops a stale OM address, so the panel takes DHCP (rescue after a wrong OM address).
  if (decision.clear_om)
  {
    patch["om_ip_addr"] = "";
    patch["om_ip_mask"] = "";
    patch["om_ip_gw"] = "";
    patch["om_ip_dns1"] = "";
    patch["om_ip_dns2"] = "";
  }
  // Zapis do NVS idzie z zadania ui (Z-17); czas w dzienniku pozwala operatorowi sprawdzić,
  // czy mieści się w limicie 100 ms dla zadania ui (CLAUDE.md §8).
  const int64_t save_start_us = esp_timer_get_time();
  const config_store::UpdateResult r = config_store::update(patch.as<JsonObjectConst>(),
                                                   settings::SaveSource::User);
  const int64_t save_ms = (esp_timer_get_time() - save_start_us) / uptime::kUsPerMs;
  LOGI(kTag, "ip_mode save took %ld ms", static_cast<long>(save_ms));
  if (!r.ok())
  {
    LOGW(kTag, "ip_mode change rejected: %s", settings::error_message(r.validation.error));
    lv_obj_t *mb = lv_msgbox_create(nullptr);
    lv_msgbox_add_title(mb, "B\xc5\x82\xc4\x85\x64 zapisu");
    lv_msgbox_add_text(mb, settings::error_message(r.validation.error));
    lv_msgbox_add_close_button(mb);

    // The refused save changed nothing: the copy still holds the saved mode.
    s_last_displayed_ip_mode = ip_mode_to_index(current->ip_mode);
    if (w.ip_mode_dd != nullptr)
    {
      lv_dropdown_set_selected(w.ip_mode_dd, s_last_displayed_ip_mode);
    }
  }
  else
  {
    s_last_displayed_ip_mode = s_pending_ip_mode_idx;
  }
}

// Address mode chosen in the dropdown: a mode the settings do not allow is refused at once, any
// other one asks for confirmation (a new address may cut off the web page).
void on_ip_mode_changed(lv_event_t *)
{
  const uint32_t idx = lv_dropdown_get_selected(w.ip_mode_dd);
  const settings::Settings *s = ui_settings();
  if (idx >= kIpModeCount || s == nullptr)
  {
    return;
  }
  const settings::IpModeDecision decision = settings::evaluate_ip_mode_choice(idx, *s);
  if (!decision.allowed)
  {
    s_last_displayed_ip_mode = ip_mode_to_index(s->ip_mode);
    lv_dropdown_set_selected(w.ip_mode_dd, s_last_displayed_ip_mode);

    lv_obj_t *mb = lv_msgbox_create(nullptr);
    lv_msgbox_add_title(mb, "Tryb niedost\xc4\x99pny");
    lv_msgbox_add_text(mb, decision.error_msg_pl ? decision.error_msg_pl : "Wybrany tryb jest niedost\xc4\x99pny.");
    lv_msgbox_add_close_button(mb);
    return;
  }

  s_pending_ip_mode_idx = idx;
  s_ip_mode_confirm_open = true;

  // Zmiana adresu może odciąć WWW – potwierdzenie
  const char *texts[] = {
    "openClu we\xc5\xbamie adres z DHCP, a po dodaniu w Object Managerze - adres nadany przez OM.",
    "openClu przyjmie adres wpisany w WWW.",
  };
  lv_obj_t *mb = lv_msgbox_create(nullptr);
  lv_msgbox_add_title(mb, "Zmiana trybu adresu IP");
  lv_msgbox_add_text(mb, texts[idx]);
  lv_obj_t *btn_yes = lv_msgbox_add_footer_button(mb, "Zmie\xc5\x84");
  lv_obj_add_event_cb(btn_yes, on_confirmed_ip_mode, LV_EVENT_CLICKED, mb);
  lv_obj_t *btn_no = lv_msgbox_add_footer_button(mb, "Anuluj");
  lv_obj_add_event_cb(btn_no, on_cancel_ip_mode, LV_EVENT_CLICKED, mb);
  s_ip_mode_box = mb;
}

// ---------------- budowa ----------------

// Builds the status bar: host name, clock, signal bars and the panel address.
void build_top_bar(lv_obj_t *scr)
{
  lv_obj_t *bar = lv_obj_create(scr);
  lv_obj_set_size(bar, LV_PCT(100), theme::kTopBarHeight);
  lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 0);
  lv_obj_set_style_radius(bar, 0, 0);
  lv_obj_set_style_border_width(bar, 0, 0);
  lv_obj_set_style_bg_color(bar, theme::surface(), 0);
  lv_obj_set_style_pad_hor(bar, theme::kPad, 0);
  lv_obj_set_style_pad_ver(bar, 0, 0);
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

  w.bar_host = lv_label_create(bar);
  lv_obj_align(w.bar_host, LV_ALIGN_LEFT_MID, 0, 0);
  w.bar_clock = lv_label_create(bar);
  lv_obj_align(w.bar_clock, LV_ALIGN_CENTER, 0, 0);
  // po prawej: paski sygnału + adres IP
  lv_obj_t *right = lv_obj_create(bar);
  lv_obj_set_size(right, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_opa(right, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(right, 0, 0);
  lv_obj_set_style_pad_all(right, 0, 0);
  lv_obj_set_style_pad_column(right, theme::kStatusIconGap, 0);
  lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(right, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_remove_flag(right, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_align(right, LV_ALIGN_RIGHT_MID, 0, 0);

  lv_obj_t *signal = lv_obj_create(right);
  lv_obj_set_size(signal, LV_SIZE_CONTENT, kSignalBars * kSignalBarStep);
  lv_obj_set_style_bg_opa(signal, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(signal, 0, 0);
  lv_obj_set_style_pad_all(signal, 0, 0);
  lv_obj_set_style_pad_column(signal, theme::kSignalBarGap, 0);
  lv_obj_set_flex_flow(signal, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(signal, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lv_obj_remove_flag(signal, LV_OBJ_FLAG_SCROLLABLE);
  for (uint8_t i = 0; i < kSignalBars; ++i)
  {
    lv_obj_t *b = lv_obj_create(signal);
    lv_obj_set_size(b, kSignalBarWidth, kSignalBarStep * (i + 1));
    lv_obj_set_style_radius(b, 1, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_style_bg_color(b, theme::text_muted(), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_40, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    w.bar_level[i] = b;
  }
  w.bar_net = lv_label_create(right);
  for (lv_obj_t *l : {w.bar_host, w.bar_clock, w.bar_net})
  {
    lv_obj_set_style_text_font(l, theme::font_small(), 0);
    lv_label_set_text(l, "");
  }
}

// Builds the Start tab: clock, date and the network and power cards.
void build_start_tab(lv_obj_t *tab)
{
  lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(tab, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(tab, theme::kPad, 0);

  w.clock = lv_label_create(tab);
  lv_obj_set_style_text_font(w.clock, theme::font_clock(), 0);
  lv_label_set_text(w.clock, "--:--");
  w.date = lv_label_create(tab);
  lv_obj_set_style_text_font(w.date, theme::font_title(), 0);
  lv_obj_set_style_text_color(w.date, theme::text_muted(), 0);
  lv_label_set_text(w.date, "czas nie jest zsynchronizowany");

  lv_obj_t *row = lv_obj_create(tab);
  lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(row, 0, 0);
  lv_obj_set_style_pad_all(row, 0, 0);
  lv_obj_set_style_pad_column(row, theme::kPad, 0);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *c1 = make_card(row, LV_SYMBOL_WIFI " SIEĆ", &w.net_card);
  lv_obj_t *c2 = make_card(row, LV_SYMBOL_POWER " ZASILANIE", &w.power_card);
  // Exception to the service-screen minimum (CLAUDE.md §8), operator decision 2026-10-15: AP start without waiting.
  w.ap_button = make_button(c1, LV_SYMBOL_WIFI " Uruchom punkt dostępowy", on_start_ap, theme::accent());
  lv_obj_add_flag(w.ap_button, LV_OBJ_FLAG_HIDDEN);
  for (lv_obj_t *c : {c1, c2})
  {
    lv_obj_set_flex_grow(c, 1);
    lv_obj_set_height(c, LV_SIZE_CONTENT);
  }
}

// Builds the Diagnostyka tab: test buttons and dropdowns and the result area.
void build_diag_tab(lv_obj_t *tab)
{
  lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(tab, theme::kPad, 0);

  lv_obj_t *col = lv_obj_create(tab);
  lv_obj_set_size(col, theme::kSideColumnWidth, LV_PCT(100));
  lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(col, 0, 0);
  lv_obj_set_style_pad_all(col, 0, 0);
  lv_obj_set_style_pad_row(col, theme::kPad, 0);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  make_button(col, LV_SYMBOL_REFRESH " Autotest", on_selftest, theme::accent());
  make_button(col, LV_SYMBOL_IMAGE " Test kolorów", on_color_test, theme::surface());
  make_button(col, LV_SYMBOL_EDIT " Test dotyku", on_touch_test, theme::surface());

  lv_obj_t *out = lv_obj_create(tab);
  lv_obj_set_height(out, LV_PCT(100));
  lv_obj_set_flex_grow(out, 1);
  lv_obj_set_style_bg_color(out, theme::surface(), 0);
  lv_obj_set_style_border_width(out, 0, 0);
  // The tfbus image shows its module state above the self-test text (the Grenton tab is not built there).
  if constexpr (board::kFeatures.tfbus_slave)
  {
    lv_obj_set_flex_flow(out, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(out, theme::kPad, 0);
    tfbus_status_create(out);
  }
  w.diag_result = lv_label_create(out);
  lv_obj_set_width(w.diag_result, LV_PCT(100));
  lv_label_set_long_mode(w.diag_result, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(w.diag_result, theme::font_small(), 0);
  lv_label_set_text(w.diag_result, "Autotest sprawdza PSRAM, flash, partycje, NVS, pamięć, I2C (CH422G, GT911), "
                                   "LCD, Wi-Fi i czas. Ten sam test: WWW → Serwis → Autotest.");
}

// Builds the System tab: firmware and memory information and the address mode and power buttons.
void build_system_tab(lv_obj_t *tab)
{
  lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(tab, theme::kPad, 0);

  lv_obj_t *info = lv_obj_create(tab);
  lv_obj_set_height(info, LV_PCT(100));
  lv_obj_set_flex_grow(info, 1);
  lv_obj_set_style_bg_color(info, theme::surface(), 0);
  lv_obj_set_style_border_width(info, 0, 0);
  w.sys_info = lv_label_create(info);
  lv_obj_set_width(w.sys_info, LV_PCT(100));
  lv_label_set_long_mode(w.sys_info, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(w.sys_info, theme::font_small(), 0);
  lv_label_set_text(w.sys_info, "");

  lv_obj_t *col = lv_obj_create(tab);
  lv_obj_set_size(col, theme::kSideColumnWidth, LV_PCT(100));
  lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(col, 0, 0);
  lv_obj_set_style_pad_all(col, 0, 0);
  lv_obj_set_style_pad_row(col, theme::kPad, 0);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);

  // Tryb adresu IP (D-06): ratunek, gdy OM nada adres, pod którym panel jest nieosiągalny
  make_dropdown(col, LV_SYMBOL_WIFI " Tryb adresu IP", kIpModeOptions, on_ip_mode_changed);
  // Zapisz wskaźnik do listy, aby main_refresh() mógł ustawić bieżący wybór
  lv_obj_t *last = lv_obj_get_child(col, lv_obj_get_child_count(col) - 1);
  w.ip_mode_dd = last; // make_dropdown tworzy etykietę i dropdown; ostatni to dropdown

  make_button(col, LV_SYMBOL_REFRESH " Uruchom ponownie", on_restart, theme::error());
}

// ---------------- odświeżanie ----------------

// Updates the clock, the date and the clock of the status bar (dashes while time is not synced).  Without the
// network the line under the clock names the cause the user can fix (no Wi-Fi), not its consequence (no time).
void refresh_clock(const net::Status &n)
{
  char hm[8];
  if (!n.time_synced || !net::local_time(hm, sizeof(hm), "%H:%M"))
  {
    set_text_if_changed(w.clock, "--:--");
    set_text_if_changed(w.bar_clock, "");
    if (n.uplink_up)
    {
      set_text_if_changed(w.date, "czas nie jest zsynchronizowany");
    }
    else
    {
      set_text_if_changed(w.date, n.ap_active ? "brak sieci – tryb konfiguracji" : "brak połączenia z siecią");
    }
    return;
  }
  set_text_if_changed(w.clock, hm);
  set_text_if_changed(w.bar_clock, hm);
  const time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  char date[64];
  snprintf(date, sizeof(date), "%s, %d %s %d", kDays[t.tm_wday % 7], t.tm_mday, kMonths[t.tm_mon % 12],
           t.tm_year + 1900);
  set_text_if_changed(w.date, date);
}

// Paski sygnału: kolor wg jakości, wygaszone przy braku połączenia (level -1).
// Styl zmieniany tylko przy zmianie poziomu.
void refresh_signal(int level)
{
  if (level == s_signal_shown)
  {
    return;
  }
  s_signal_shown = level;
  const lv_color_t on = level >= 3 ? theme::ok() : (level == 2 ? theme::warn() : theme::error());
  for (int i = 0; i < kSignalBars; ++i)
  {
    const bool lit = i < level || (level == 0 && i == 0); // poziom 0: jeden czerwony pasek
    lv_obj_set_style_bg_color(w.bar_level[i], lit ? on : theme::text_muted(), 0);
    lv_obj_set_style_bg_opa(w.bar_level[i], lit ? LV_OPA_COVER : LV_OPA_40, 0);
  }
}

// Network card text while the configuration AP runs without the client network: the missing network (if one is
// configured), the AP name, that it is open (no password, op. 2026-11-02) and the page address.  ui task.
void refresh_net_ap(const net::Status &n, char *buf, size_t size)
{
  const settings::Settings *s = ui_settings();
  if (s != nullptr && s->wifi_ssid[0] != '\0')
  {
    snprintf(buf, size, "Brak sieci „%s”\nTryb konfiguracji: sieć „%s” (otwarta)\nWWW: http://%s",
             s->wifi_ssid, n.ssid, n.ip);
  }
  else
  {
    snprintf(buf, size, "Tryb konfiguracji: sieć „%s” (otwarta)\nWWW: http://%s", n.ssid, n.ip);
  }
}

// Text of the network card while the station connects: the network, the last address when there was one, and the
// AP note that tells the user what happens next while the screen shows the outage (wanted_mode()).  ui task.
void net_connecting_text(const net::Status &n, char *buf, size_t size)
{
  const char *ssid = n.ssid[0] != '\0' ? n.ssid : "?";
  const auto minutes = static_cast<unsigned long>(cfg::kWifiApFallbackMs / 60000u);
  if (n.last_ip[0] != '\0')
  {
    snprintf(buf, size, "Łączenie z „%s”…\nOstatni adres IP %s\nBez sieci AP konfiguracyjny po %lu min", ssid,
             n.last_ip, minutes);
  }
  else
  {
    snprintf(buf, size, "Łączenie z „%s”…\nBez sieci AP konfiguracyjny po %lu min", ssid, minutes);
  }
}

// Updates the network card, the visibility of its AP button and the address of the status bar.  ui task.
void refresh_net(const net::Status &n)
{
  char buf[224]; // the AP text: two SSIDs of up to 32 bytes, Polish UTF-8 and the address
  switch (n.mode)
  {
  case net::Mode::Eth:
    snprintf(buf, sizeof(buf), "Ethernet\nIP %s", n.ip);
    break;
  case net::Mode::Sta:
    snprintf(buf, sizeof(buf), "%s\nIP %s\nSygnał %d dBm – %s", n.ssid, n.ip, n.rssi,
             kSignalNames[wifiscan::signal_bars(n.rssi)]);
    break;
  case net::Mode::Ap:
    refresh_net_ap(n, buf, sizeof(buf));
    break;
  case net::Mode::Connecting:
    net_connecting_text(n, buf, sizeof(buf));
    break;
  case net::Mode::Off:
    snprintf(buf, sizeof(buf), "Wi-Fi wyłączone");
    break;
  }
  set_text_if_changed(w.net_card, buf);
  // The AP button follows the snapshot: only while the uplink is down, no AP runs and ap_mode allows one.
  const bool show_ap = n.read && !n.uplink_up && !n.ap_active && n.ap_allowed;
  if (show_ap == lv_obj_has_flag(w.ap_button, LV_OBJ_FLAG_HIDDEN))
  {
    if (show_ap)
    {
      lv_obj_remove_flag(w.ap_button, LV_OBJ_FLAG_HIDDEN);
    }
    else
    {
      lv_obj_add_flag(w.ap_button, LV_OBJ_FLAG_HIDDEN);
    }
  }

  // adres zawsze widoczny w pasku: bieżący, a w trakcie ponownego łączenia –
  // ostatni przydzielony (z ikoną ostrzeżenia)
  const char *ip = n.ip[0] != '\0' ? n.ip : n.last_ip;
  char bar[48];
  if (n.mode == net::Mode::Sta || n.mode == net::Mode::Eth)
  {
    snprintf(bar, sizeof(bar), "%s", ip);
  }
  else
  {
    snprintf(bar, sizeof(bar), LV_SYMBOL_WARNING " %s", ip[0] != '\0' ? ip : net::mode_name(n.mode));
  }
  set_text_if_changed(w.bar_net, bar);
  refresh_signal(n.uplink_up ? static_cast<int>(wifiscan::signal_bars(n.rssi)) : -1);
}

// Updates the power card from the screen-off setting and the power manager state.
void refresh_power()
{
  // Treść stała między zmianami ustawień (bez sekundowego odliczania) – etykieta
  // nie jest przerysowywana co sekundę.
  const settings::Settings *s = ui_settings();
  if (s == nullptr)
  {
    return;
  }
  const uint32_t off_s = s->screen_off_s;
  const power_manager::Status p = power_manager::status();
  char buf[160];
  if (p.backlight_external)
  {
    // Decision 2026-10-10: a bound module output owns the screen; the panel does not turn it off.
    snprintf(buf, sizeof(buf), "Ekran sterowany wyjściem z projektu CLU\nWygaszanie ekranu openClu wyłączone");
  }
  else if (off_s == 0)
  {
    snprintf(buf, sizeof(buf), "Ekran włączony\nAutomatyczne wygaszanie wyłączone");
  }
  else if ((p.inhibit_mask & ~power::kInhibitDeepSleepOnly) != 0) // blokada tylko snu nie wstrzymuje wygaszania
  {
    snprintf(buf, sizeof(buf), "Ekran włączony\nWygaszanie wstrzymane");
  }
  else
  {
    snprintf(buf, sizeof(buf), "Ekran włączony\nWygaszenie po %lu s bezczynności",
             static_cast<unsigned long>(off_s));
  }
  set_text_if_changed(w.power_card, buf);
}

// Polish line of the crash escalation of this boot (what is left out, status_text::safe_mode).  The decision is fixed
// until the next restart, so the text is built once and kept; not inlined, so its locals stay out of the frame of
// service_refresh (the deepest ui path).  ui task only.
[[gnu::noinline]] const char *safe_mode_text()
{
  static char s_text[96] = {};
  if (s_text[0] != '\0')
  {
    return s_text;
  }
  crash_escalation::Decision d;
  d.level = supervisor::level();
  d.web = supervisor::web_mode();
  d.net = supervisor::net_mode();
  d.settings = supervisor::settings_defaults() ? crash_escalation::SettingsMode::Defaults
                                               : crash_escalation::SettingsMode::Stored;
  for (uint8_t i = 0; i < crash_escalation::kSubsystems; ++i)
  {
    if (supervisor::disabled(static_cast<crash_escalation::Subsystem>(i)))
    {
      d.disabled_mask |= static_cast<uint8_t>(1u << i);
    }
  }
  return status_text::safe_mode(d, s_text, sizeof s_text);
}

// Polish state of the startupPortal registration for the System tab; "–" while the net snapshot is busy, and
// always "–" without net::kStartupPortal (net::portal_status() is not defined then).
[[gnu::noinline]] const char *portal_text()
{
  if constexpr (net::kStartupPortal)
  {
    const net::PortalStatus p = net::portal_status();
    return p.read ? status_text::portal_state(p.state) : "–";
  }
  return "–";
}

// The "Portal: <state>" line of the System tab with its leading line break; empty in a build without the
// startupPortal registration (G6, Z-932).  Writes into `out` and returns it.
const char *portal_line(char *out, size_t cap)
{
  out[0] = '\0';
  if constexpr (net::kStartupPortal)
  {
    snprintf(out, cap, "\nPortal: %s", portal_text());
  }
  return out;
}

// Updates the System information label (firmware, uptime in minutes, reset and wake cause in Polish,
// memory, the startupPortal registration state, an NVS erased at this start, Z-870).
void refresh_system(const net::Status &n)
{
  char reset[80];
  status_text::reset_reason(supervisor::reset_reason_text(), reset, sizeof reset);
  char buf[640];
  char portal[48];
  // czas pracy z dokładnością do minuty – etykieta zmienia się raz na minutę, nie co sekundę
  const uint32_t up = uptime::seconds();
  snprintf(buf, sizeof(buf),
           "Firmware: %s\nKompilacja: %s (%s)\nCzas pracy: %lu d %02lu:%02lu\nOstatni reset: %s\n"
           "Wybudzenie: %s\nRAM wewn.: %u KB wolne (min %u KB)\nPSRAM: %u KB wolne\nMAC: %s\n"
           "Tryb awaryjny: %s   Firmware potwierdzony: %s%s\nUstawienia (NVS): %s",
           build_info::version(), build_info::build_time(), build_info::git_rev(),
           static_cast<unsigned long>(up / 86400),
           static_cast<unsigned long>((up / 3600) % 24), static_cast<unsigned long>((up / 60) % 60),
           reset, status_text::wake_cause(power_manager::wake_cause_name(power_manager::status().wake_cause)),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
           static_cast<unsigned>(psram::sizes().free / 1024), n.mac,
           safe_mode_text(), supervisor::ota_pending_verify() ? "NIE (trwa ocena)" : "tak",
           portal_line(portal, sizeof portal),
           boot_mark::state_text(boot_marker::state()));
  set_text_if_changed(w.sys_info, buf);
}

// Zakładka bez bezwładności i sprężystego odbicia: treść przesuwa się tylko razem
// z palcem. W trybie FULL każda klatka animacji to pełne przerysowanie ramki w PSRAM,
// a przy pracy Wi-Fi takie serie zakłócały odświeżanie ekranu (kreski przy przewijaniu).
lv_obj_t *add_tab(lv_obj_t *tv, const char *name)
{
  lv_obj_t *tab = lv_tabview_add_tab(tv, name);
  lv_obj_remove_flag(tab, LV_OBJ_FLAG_SCROLL_MOMENTUM);
  lv_obj_remove_flag(tab, LV_OBJ_FLAG_SCROLL_ELASTIC);
  return tab;
}

} // namespace

enum class ScreenMode { None, SmartPanel, Service };
static ScreenMode s_current_mode = ScreenMode::None;
// The service view is forced because the network is missing (wanted_mode()).
static bool s_forced_service = false;
// The user asked for the service view with the start-up touch hold (request_service_view()); until restart.
static bool s_user_service = false;
// millis() when the uplink was last seen up (start counts as up): the outage time of wanted_mode().
static uint32_t s_uplink_seen_ms = 0;

// The SmartPanel screen of the tfbus image has no source (tfbus::smart_panel_screen_fault: another module type, no
// model, the UART failed, no snapshot in time): the service view is shown and the reason is on its TF-Bus card.  The
// change of the reason is logged once.  Always false in the CLU image.  ui task only.
static bool module_screen_failed()
{
  if constexpr (board::kFeatures.tfbus_slave)
  {
    static const char *s_last_fault = nullptr;
    const char *fault = tfbus::smart_panel_screen_fault();
    if (fault != s_last_fault)
    {
      s_last_fault = fault;
      if (fault != nullptr)
      {
        LOGW(kTag, "SmartPanel screen: service view (%s)", fault);
      }
      else
      {
        LOGI(kTag, "SmartPanel screen: module model shown");
      }
    }
    return fault != nullptr;
  }
  else
  {
    return false;
  }
}

// Screen view to show: the configured screen_mode, except that the service view replaces the SmartPanel view while
// the SmartPanel screen of the tfbus image has no source (module_screen_failed) or the uplink has no address and the
// configuration AP runs or the outage reached cfg::kNoNetworkServiceViewMs, so the user sees the network state (and
// later the AP name and address) on the screen.
// Entering that state wakes the screen once (the screen-off timer applies again afterwards).  ui task only.
static ScreenMode wanted_mode()
{
  // Without the SmartPanel screen in the image (a tfbus image without a SmartPanel type) the service view is the only
  // one.
  if constexpr (!board::kFeatures.smartpanel)
  {
    return ScreenMode::Service;
  }
  const settings::Settings *s = ui_settings();
  if (s == nullptr || std::strcmp(s->screen_mode, "smartpanel") != 0)
  {
    s_forced_service = false;
    return ScreenMode::Service;
  }
  if (s_user_service || module_screen_failed())
  {
    return ScreenMode::Service;
  }
  const net::Status n = net::status();
  // A busy snapshot lock (read = false) keeps the last decision: an empty Status would flip the view for one pass.
  const uint32_t now = millis();
  if (n.read && n.uplink_up)
  {
    s_uplink_seen_ms = now;
  }
  const bool forced = n.read ? ui_display_state::force_service_screen(n.ap_active, n.uplink_up,
                                                                       now - s_uplink_seen_ms,
                                                                       cfg::kNoNetworkServiceViewMs)
                             : s_forced_service;
  if (forced != s_forced_service)
  {
    s_forced_service = forced;
    LOGI(kTag, forced ? "no network: service view" : "network back: SmartPanel view");
    if (forced)
    {
      // Wake failure (lock busy) only leaves the screen dark until a touch; the view is right either way.
      (void)power_manager::request(power_manager::Action::Wake);
    }
  }
  return forced ? ScreenMode::Service : ScreenMode::SmartPanel;
}

static void service_refresh();

// Builds the service tab view and all its diagnostic and system tabs.
static void service_create()
{
  reset_view_caches();
  lv_obj_t *scr = lv_screen_active();
  lv_obj_set_style_bg_color(scr, theme::bg(), 0);
  lv_obj_set_style_text_font(scr, theme::font_normal(), 0);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  build_top_bar(scr);

  lv_obj_t *tv = lv_tabview_create(scr);
  lv_obj_set_size(tv, LV_PCT(100),
                  static_cast<int32_t>(lv_display_get_vertical_resolution(nullptr)) - theme::kTopBarHeight);
  lv_obj_align(tv, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_tabview_set_tab_bar_position(tv, LV_DIR_BOTTOM);
  lv_tabview_set_tab_bar_size(tv, theme::kTabBarHeight);
  lv_obj_set_style_bg_color(tv, theme::bg(), 0);
  // zakładki tylko przyciskami paska (przełączenie bez animacji) – przesuwanie palcem
  // między zakładkami to animowane przewijanie z dociąganiem (patrz add_tab)
  lv_obj_remove_flag(lv_tabview_get_content(tv), LV_OBJ_FLAG_SCROLLABLE);

  build_start_tab(add_tab(tv, LV_SYMBOL_HOME " Start"));
  // The CLU tab only with the CLU emulation (grenton_status.cpp is not built otherwise, G3).
  if constexpr (board::kFeatures.clu)
  {
    grenton_status_create(add_tab(tv, LV_SYMBOL_DRIVE " CLU"));
  }
  build_diag_tab(add_tab(tv, LV_SYMBOL_SETTINGS " Diagnostyka"));
  build_system_tab(add_tab(tv, LV_SYMBOL_LIST " System"));

  service_refresh();
}

// Refreshes the labels and data inside the service screen tabs.
static void service_refresh()
{
  const net::Status n = net::status();
  const settings::Settings *s = ui_settings();
  if (s != nullptr)
  {
    set_text_if_changed(w.bar_host, s->hostname);
  }
  refresh_clock(n);
  refresh_net(n);
  refresh_power();
  refresh_system(n);
  if constexpr (board::kFeatures.clu)
  {
    if (s != nullptr)
    {
      grenton_status_refresh(*s, n);
    }
  }
  if constexpr (board::kFeatures.tfbus_slave)
  {
    tfbus_status_refresh();
  }
  // Synchronizuj dropdown trybu adresu z bieżącym ustawieniem tylko przy zmianie
  if (w.ip_mode_dd != nullptr && !s_ip_mode_confirm_open && s != nullptr)
  {
    const uint32_t current_idx = ip_mode_to_index(s->ip_mode);
    if (current_idx != s_last_displayed_ip_mode)
    {
      s_last_displayed_ip_mode = current_idx;
      lv_dropdown_set_selected(w.ip_mode_dd, current_idx);
    }
  }
}

// Start-up touch hold: the service view until restart (wanted_mode()); logged once.  ui task only.
void request_service_view()
{
  if (!s_user_service)
  {
    s_user_service = true;
    LOGI(kTag, "service view opened by the start-up touch hold");
  }
}

// Marks the ui settings copy stale (any task; only sets a flag, CR-5).
void settings_changed()
{
  s_cfg_dirty.store(true, std::memory_order_release);
}

// The ui settings copy, refreshed when a save happened since the last call; nullptr without memory for the block
// (logged once, the settings-dependent texts then keep their last state).  ui task only.
const settings::Settings *ui_settings()
{
  if (!s_cfg)
  {
    s_cfg = psram::make_array<settings::Settings>(1);
    if (!s_cfg)
    {
      if (!s_cfg_alloc_logged)
      {
        s_cfg_alloc_logged = true;
        LOGE(kTag, "no memory for the ui settings copy");
      }
      return nullptr;
    }
    s_cfg_dirty.store(true, std::memory_order_release);
  }
  if (s_cfg_dirty.exchange(false, std::memory_order_acq_rel))
  {
    config_store::get_into(s_cfg[0]);
  }
  return &s_cfg[0];
}

// Builds the whole screen and fills it once.
void main_create()
{
  if (wanted_mode() == ScreenMode::SmartPanel)
  {
    s_current_mode = ScreenMode::SmartPanel;
    if constexpr (board::kFeatures.smartpanel)
    {
      smartpanel::smartpanel_screen_create();
    }
  }
  else
  {
    s_current_mode = ScreenMode::Service;
    service_create();
  }
}

// Live switch of the screen view to `target`: tears down the current view (SmartPanel screen, or the service view's
// IP-mode dialog on the top layer and the Grenton tab labels), cleans the screen and builds the new view.  ui task.
static void switch_view(ScreenMode target)
{
  LOGI(kTag, "live-switching screen mode from %s to %s",
       s_current_mode == ScreenMode::SmartPanel ? "smartpanel" : "service",
       target == ScreenMode::SmartPanel ? "smartpanel" : "service");

  // Clean up active screen (deletes all children of the active screen)
  if (s_current_mode == ScreenMode::SmartPanel)
  {
    if constexpr (board::kFeatures.smartpanel)
    {
      smartpanel::smartpanel_screen_destroy();
    }
  }
  else
  {
    // The dialog lives on lv_layer_top and the Grenton tab keeps label pointers: neither survives the clean.
    close_ip_mode_dialog();
    if constexpr (board::kFeatures.clu)
    {
      grenton_status_teardown();
    }
    if constexpr (board::kFeatures.tfbus_slave)
    {
      tfbus_status_teardown();
    }
  }
  lv_obj_clean(lv_screen_active());
  w = {}; // clear widgets struct

  // Free background buffer if transitioning from SmartPanel to Service mode
  if constexpr (board::kFeatures.smartpanel)
  {
    if (target == ScreenMode::Service)
    {
      smartpanel::request_skin(nullptr);
    }
  }

  s_current_mode = target;
  if (s_current_mode == ScreenMode::SmartPanel)
  {
    if constexpr (board::kFeatures.smartpanel)
    {
      smartpanel::smartpanel_screen_create();
    }
  }
  else
  {
    service_create();
  }
}

// Refreshes every label from the snapshots (called every cfg::kUiStatusRefreshMs); switches the view first when the
// wanted mode changed.  ui task.
void main_refresh()
{
  const ScreenMode target_mode = wanted_mode();

  if (s_current_mode != target_mode)
  {
    // Pool check (and growth, or a due retry of a failed chunk) before the new view allocates its widgets.
    lvgl_pool_service();
    switch_view(target_mode);
    return;
  }

  if (s_current_mode == ScreenMode::SmartPanel)
  {
    if constexpr (board::kFeatures.smartpanel)
    {
      smartpanel::smartpanel_screen_refresh();
    }
  }
  else
  {
    service_refresh();
  }
}

// Called on every ui loop pass; posts waiting key releases and delegates to the fast SmartPanel tick in SmartPanel
// mode.
// The 1 s refresh keeps slow updates (skin, separators, config read); this tick handles
// the FeedbackWindow-driven parts (press flash, beep frame, OLED seq change) at
// the ui loop period (5–30 ms) so 150 ms effects are reliably visible (Z-141).
void main_tick()
{
  if constexpr (board::kFeatures.smartpanel)
  {
    // Releases refused by the queue go out in every view (R09-06).
    smartpanel::smartpanel_screen_flush_releases();
  }
  if (s_current_mode == ScreenMode::SmartPanel)
  {
    if constexpr (board::kFeatures.smartpanel)
    {
      smartpanel::smartpanel_screen_tick();
    }
  }
}

} // namespace ui::service
