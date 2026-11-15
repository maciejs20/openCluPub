// "Aktualizacja firmware" overlay on the LVGL top layer: progress of an update sent from the web page
// and its result; a failure hides itself after cfg::kUiOtaErrorVisibleMs.  ui task only (ota_overlay.h).

#include "ui/service/ota_overlay.h"

#include <Arduino.h>
#include <lvgl.h>

#include "app/app_config.h"
#include "ui/theme.h"

namespace ui::service
{

namespace
{

// Widgets of the overlay; created once by ota_overlay_create().
lv_obj_t *s_root = nullptr;
lv_obj_t *s_title = nullptr;
// True while the title shows the progress text and colour (set once per update run, cleared by the result).
bool s_title_progress = false;
lv_obj_t *s_bar = nullptr;
lv_obj_t *s_label = nullptr;
// millis() at which the failure message hides; 0 = no pending hide.
uint32_t s_hide_at_ms = 0;

// Shows the overlay and cancels a pending hide.
void show()
{
  lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
  s_hide_at_ms = 0;
}

} // namespace

// Builds the hidden overlay once at start: a dimmed full-screen layer that takes the touches, with a card
// holding the title, the progress bar and the status line.
void ota_overlay_create()
{
  // półprzezroczyste tło blokuje dotyk pod spodem (LV_OBJ_FLAG_CLICKABLE)
  s_root = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_root, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(s_root, theme::overlay_dim(), 0);
  lv_obj_set_style_bg_opa(s_root, LV_OPA_80, 0);
  lv_obj_set_style_border_width(s_root, 0, 0);
  lv_obj_set_style_radius(s_root, 0, 0);
  lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t *card = lv_obj_create(s_root);
  lv_obj_set_size(card, theme::kOtaCardWidth, theme::kOtaCardHeight);
  lv_obj_center(card);
  lv_obj_set_style_bg_color(card, theme::surface(), 0);
  lv_obj_set_style_radius(card, theme::kRadius, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(card, theme::kOtaRowGap, 0);

  s_title = lv_label_create(card);
  lv_obj_set_style_text_font(s_title, theme::font_title(), 0);
  lv_label_set_text(s_title, LV_SYMBOL_DOWNLOAD " Aktualizacja firmware");

  s_bar = lv_bar_create(card);
  lv_obj_set_size(s_bar, theme::kOtaBarWidth, theme::kOtaBarHeight);
  lv_bar_set_range(s_bar, 0, 100);

  s_label = lv_label_create(card);
  lv_label_set_text(s_label, "");
}

// Shows the progress of a running update (`percent` 0-100).
void ota_overlay_update(int percent)
{
  show();
  // Title colour and text only on the change to the progress state, not on every percent.
  if (!s_title_progress)
  {
    lv_obj_set_style_text_color(s_title, theme::text_on_dark(), 0);
    lv_label_set_text(s_title, LV_SYMBOL_DOWNLOAD " Aktualizacja firmware");
    s_title_progress = true;
  }
  lv_bar_set_value(s_bar, percent, LV_ANIM_OFF);
  lv_label_set_text_fmt(s_label, "%d%% – nie wyłączaj zasilania", percent);
}

// Shows the result: success stays until the restart, a failure hides after cfg::kUiOtaErrorVisibleMs (0 is
// reserved for "no pending hide", so a deadline that wraps to 0 becomes 1).
void ota_overlay_finish(bool ok)
{
  show();
  s_title_progress = false;
  if (ok)
  {
    lv_bar_set_value(s_bar, 100, LV_ANIM_OFF);
    lv_obj_set_style_text_color(s_title, theme::ok(), 0);
    lv_label_set_text(s_title, LV_SYMBOL_OK " Firmware wgrany");
    lv_label_set_text(s_label, "Ponowne uruchomienie…");
  }
  else
  {
    lv_obj_set_style_text_color(s_title, theme::error(), 0);
    lv_label_set_text(s_title, LV_SYMBOL_WARNING " Aktualizacja nieudana");
    lv_label_set_text(s_label, "Działa dotychczasowy firmware. Szczegóły w dzienniku WWW.");
    s_hide_at_ms = millis() + cfg::kUiOtaErrorVisibleMs;
    if (s_hide_at_ms == 0)
    {
      s_hide_at_ms = 1;
    }
  }
}

// Called about once a second: hides the overlay when the failure message has been shown long enough.
void ota_overlay_tick()
{
  if (s_hide_at_ms != 0 && static_cast<int32_t>(millis() - s_hide_at_ms) >= 0)
  {
    s_hide_at_ms = 0;
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
  }
}

} // namespace ui::service
