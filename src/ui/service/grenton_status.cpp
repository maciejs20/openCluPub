// "Grenton" tab: builds a card of status lines and refreshes it from the module snapshot through
// lib/ui/grenton_screen; the irregularity count is the CLU and GATE faults of the fault list.  ui task only.

#include "ui/service/grenton_status.h"

#include <cstring>
#include <new>
#include <type_traits>

#include "app/app_config.h"
#include "ui/service/main_screen.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/psram.h"
#include "diag/faults.h"
#include "grenton/grenton.h"
#include "grenton/screen_input.h"
#include "status_view.h"
#include "ui/theme.h"
#include "ui/service/label_text.h"

namespace ui::service
{
namespace
{

// Labels of the card; nullptr until grenton_status_create().
struct Labels
{
  lv_obj_t *phase = nullptr;
  lv_obj_t *ip = nullptr;
  lv_obj_t *sn = nullptr;
  lv_obj_t *secret = nullptr;
  lv_obj_t *lua = nullptr;
  lv_obj_t *issues = nullptr;
};

// Working data of the tab, allocated once in PSRAM (grenton_status_create) and reused by every later build.
struct State
{
  // Last accepted snapshot (see grenton_screen::accept_snapshot); kept between refreshes.
  grenton::Snapshot shown;
  // Line texts built in the refresh.
  grenton_screen::StatusLines lines;
};
static_assert(std::is_trivially_destructible_v<State>, "State is reused by placement new without a destructor call");

constexpr const char *kTag = "ui";

Labels s_labels;
State *s_state = nullptr;
// Colour state of the irregularity line: -1 not set yet, 0 none, 1 some.
int s_issues_warn = -1;


// Creates one wrapping label of the card in `font`.
lv_obj_t *make_line(lv_obj_t *parent, const lv_font_t *font)
{
  lv_obj_t *label = lv_label_create(parent);
  lv_obj_set_width(label, LV_PCT(100));
  lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(label, font, 0);
  lv_label_set_text(label, "");
  return label;
}

} // namespace

// Drops the label pointers and the cached issue colour; the State block stays allocated for reuse.
void grenton_status_teardown()
{
  s_labels = {};
  s_issues_warn = -1;
}

// Builds the card: phase in the title font, then the address, SN, Secret Key, Lua and irregularities.
void grenton_status_create(lv_obj_t *tab)
{
  lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(tab, theme::kPad, 0);
  grenton_status_teardown();
  // The block of an earlier service view is reused (State is trivially destructible, nothing to destroy first).
  void *mem = s_state != nullptr ? s_state : psram::allocate(sizeof(State), "clu tab state", kTag);
  if (mem == nullptr)
  {
    // Without its data the tab stays empty; the rest of the screen works.
    LOGE(kTag, "clu status tab: no memory (%u B)", static_cast<unsigned>(sizeof(State)));
    return;
  }
  s_state = new (mem) State{};

  lv_obj_t *card = lv_obj_create(tab);
  lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(card, theme::surface(), 0);
  lv_obj_set_style_radius(card, theme::kRadius, 0);
  lv_obj_set_style_border_width(card, 0, 0);
  lv_obj_set_style_pad_all(card, theme::kPad, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(card, theme::kPad, 0);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

  s_labels.phase = make_line(card, theme::font_title());
  s_labels.ip = make_line(card, theme::font_normal());
  s_labels.sn = make_line(card, theme::font_normal());
  s_labels.secret = make_line(card, theme::font_title());
  lv_obj_set_style_text_color(s_labels.secret, theme::accent(), 0);
  lv_obj_add_flag(s_labels.secret, LV_OBJ_FLAG_HIDDEN);
  s_labels.lua = make_line(card, theme::font_normal());
  s_labels.issues = make_line(card, theme::font_normal());
  const settings::Settings *cfg = ui_settings();
  if (cfg != nullptr)
  {
    grenton_status_refresh(*cfg);
  }
}

// Reads the snapshots, builds the lines in lib/ui/grenton_screen and updates the labels that changed.
void grenton_status_refresh(const settings::Settings &cfg)
{
  if (s_labels.phase == nullptr || s_state == nullptr)
  {
    return;
  }
  const grenton::Snapshot next = grenton::status();
  // A busy lock returns an empty copy (read_ok false, Z-152): keep the previous data for this refresh.
  if (next.read_ok && grenton_screen::accept_snapshot(s_state->shown.running, next.running))
  {
    s_state->shown = next;
  }
  const grenton::Snapshot &g = s_state->shown;
  grenton_screen::StatusLines &lines = s_state->lines;
  // The Secret Key is a setting (CLAUDE.md 6): taken from the settings copy of main_refresh(), never
  // from the status snapshot that the web API also copies.
  const grenton_screen::StatusInput in = grenton::screen_input(g, cfg.grenton_pass);
  // The CLU and GATE faults of the firmware fault list: the items the dashboard lists for the CLU emulation.
  const std::uint16_t issues = faults::count_areas(faults::kGrentonAreas);
  grenton_screen::format_status(in, lines, issues);
  set_text_if_changed(s_labels.phase, lines.phase);
  set_text_if_changed(s_labels.ip, lines.ip);
  set_text_if_changed(s_labels.sn, lines.sn);
  set_text_if_changed(s_labels.secret, lines.secret);
  // Hidden outside the factory phase; the flag is changed only when it differs.
  const bool hide_secret = lines.secret[0] == '\0';
  if (lv_obj_has_flag(s_labels.secret, LV_OBJ_FLAG_HIDDEN) != hide_secret)
  {
    if (hide_secret)
    {
      lv_obj_add_flag(s_labels.secret, LV_OBJ_FLAG_HIDDEN);
    }
    else
    {
      lv_obj_remove_flag(s_labels.secret, LV_OBJ_FLAG_HIDDEN);
    }
  }
  set_text_if_changed(s_labels.lua, lines.lua);
  set_text_if_changed(s_labels.issues, lines.issues);
  // Warning colour while the dashboard lists anything; restyled only when that changes.
  const int warn = issues > 0 ? 1 : 0;
  if (warn != s_issues_warn)
  {
    s_issues_warn = warn;
    lv_obj_set_style_text_color(s_labels.issues, warn != 0 ? theme::warn() : theme::ok(), 0);
  }
}

// The label's coordinates clipped to the screen; lv_obj_is_visible() also says false for a label scrolled out of its
// tab or on a tab that is not shown.
bool grenton_status_secret_area(uint16_t &x, uint16_t &y, uint16_t &w, uint16_t &h)
{
  if (s_labels.secret == nullptr || !lv_obj_is_visible(s_labels.secret))
  {
    return false;
  }
  lv_area_t a;
  lv_obj_get_coords(s_labels.secret, &a);
  const int32_t x1 = a.x1 > 0 ? a.x1 : 0;
  const int32_t y1 = a.y1 > 0 ? a.y1 : 0;
  if (a.x2 < x1 || a.y2 < y1)
  {
    return false;
  }
  x = static_cast<uint16_t>(x1);
  y = static_cast<uint16_t>(y1);
  w = static_cast<uint16_t>(a.x2 - x1 + 1);
  h = static_cast<uint16_t>(a.y2 - y1 + 1);
  return true;
}

} // namespace ui::service
