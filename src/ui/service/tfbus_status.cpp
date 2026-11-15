// TF-Bus card of the Diagnostyka tab (tfbus_status.h): one wrapping label filled from tfbus::service_text() and, in
// an image with the SmartPanel screen, the reason it falls back to this view.  ui task only.

#include "ui/service/tfbus_status.h"

#include <cstdio>
#include <cstring>

#include "bsp/board.h"
#include "tfbus/tfbus.h"
#include "ui/theme.h"
#include "ui/service/label_text.h"

namespace ui::service
{
namespace
{

// Bytes of the card text: three lines of at most about 60 bytes each and the screen line (Polish UTF-8 included).
constexpr std::size_t kTextBytes = 256;

// The card's label; nullptr until tfbus_status_create().
lv_obj_t *s_label = nullptr;

} // namespace

// The card: a surface box with one label in the normal font.
void tfbus_status_create(lv_obj_t *parent)
{
  lv_obj_t *card = lv_obj_create(parent);
  lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(card, theme::surface(), 0);
  lv_obj_set_style_radius(card, theme::kRadius, 0);
  lv_obj_set_style_border_width(card, 0, 0);
  lv_obj_set_style_pad_all(card, theme::kPad, 0);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  s_label = lv_label_create(card);
  lv_obj_set_width(s_label, LV_PCT(100));
  lv_label_set_long_mode(s_label, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(s_label, theme::font_normal(), 0);
  lv_label_set_text(s_label, "");
  tfbus_status_refresh();
}

// Drops the label pointer.
void tfbus_status_teardown()
{
  s_label = nullptr;
}

// The text of the snapshot, then "Ekran SmartPanel: <reason>" while the screen falls back to the service view; set
// only on a change.
void tfbus_status_refresh()
{
  if (s_label == nullptr)
  {
    return;
  }
  char text[kTextBytes];
  tfbus::service_text(text, sizeof text);
  if constexpr (board::kFeatures.smartpanel)
  {
    const char *fault = tfbus::smart_panel_screen_fault();
    const std::size_t len = std::strlen(text);
    if (fault != nullptr && len < sizeof text)
    {
      std::snprintf(text + len, sizeof text - len, "\nEkran SmartPanel: %s", fault);
    }
  }
  set_text_if_changed(s_label, text);
}

} // namespace ui::service
