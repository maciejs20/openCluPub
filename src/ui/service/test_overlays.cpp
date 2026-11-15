// Full-screen hardware tests on the LVGL top layer: the colour test (tap for the next plate) and the
// touch test (a marker follows the finger).  The screen does not turn off during a test (UiHold
// inhibit).  ui task only (test_overlays.h).

#include "ui/service/test_overlays.h"

#include <lvgl.h>

#include "power/power_manager.h"
#include "ui/theme.h"

namespace ui::service
{

namespace
{

// One plate of the colour test: colour, gradient end colour (0 = plain) and direction, Polish name.
struct ColorStep
{
  uint32_t color;
  uint32_t grad;        // 0 = jednolity
  lv_grad_dir_t dir;
  const char *name;
};

// Plates in order: primaries, white and black, then two gradients.
constexpr ColorStep kSteps[] = {
    {theme::kTestRed, 0, LV_GRAD_DIR_NONE, "czerwony"},
    {theme::kTestGreen, 0, LV_GRAD_DIR_NONE, "zielony"},
    {theme::kTestBlue, 0, LV_GRAD_DIR_NONE, "niebieski"},
    {theme::kTestWhite, 0, LV_GRAD_DIR_NONE, "biały"},
    {theme::kTestBlack, 0, LV_GRAD_DIR_NONE, "czarny"},
    {theme::kTestBlack, theme::kTestWhite, LV_GRAD_DIR_HOR, "gradient szarości"},
    {theme::kTestRed, theme::kTestBlue, LV_GRAD_DIR_VER, "gradient R-B"},
};
constexpr size_t kStepCount = sizeof(kSteps) / sizeof(kSteps[0]);

// The open test overlay and its parts; nullptr when no test runs.
lv_obj_t *s_overlay = nullptr;
lv_obj_t *s_caption = nullptr;
lv_obj_t *s_marker = nullptr;
lv_obj_t *s_coords = nullptr;
// Plate shown by the colour test.
size_t s_step = 0;

// Creates the opaque full-screen overlay that takes every touch and holds the screen on (UiHold).
lv_obj_t *create_overlay()
{
  power_manager::set_inhibit(power::kInhibitUiHold, true);
  lv_obj_t *o = lv_obj_create(lv_layer_top());
  lv_obj_set_size(o, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_radius(o, 0, 0);
  lv_obj_set_style_border_width(o, 0, 0);
  lv_obj_set_style_pad_all(o, 0, 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
  return o;
}

// Closes the open test (deleted after the current event ends) and releases the UiHold inhibit.
void close_overlay()
{
  if (s_overlay != nullptr)
  {
    // wołane z obsługi zdarzenia nakładki – usunięcie po zakończeniu zdarzenia
    lv_obj_delete_async(s_overlay);
    s_overlay = nullptr;
    s_caption = nullptr;
    s_marker = nullptr;
    s_coords = nullptr;
  }
  power_manager::set_inhibit(power::kInhibitUiHold, false);
}

// ---------------- test kolorów ----------------

// Paints the current plate and its caption in a colour readable on that plate.
void apply_color_step()
{
  const ColorStep &st = kSteps[s_step];
  lv_obj_set_style_bg_color(s_overlay, lv_color_hex(st.color), 0);
  lv_obj_set_style_bg_grad_dir(s_overlay, st.dir, 0);
  if (st.dir != LV_GRAD_DIR_NONE)
  {
    lv_obj_set_style_bg_grad_color(s_overlay, lv_color_hex(st.grad), 0);
  }
  lv_label_set_text_fmt(s_caption, "%u/%u  %s – stuknij, aby dalej", static_cast<unsigned>(s_step + 1),
                        static_cast<unsigned>(kStepCount), st.name);
  // Caption readable on every plate.
  const bool light = st.color == theme::kTestWhite || st.color == theme::kTestGreen;
  lv_obj_set_style_text_color(s_caption, light ? theme::text_on_light() : theme::text_on_dark(), 0);
}

// Tap on the colour test: the next plate, or closes the test after the last one.
void on_color_click(lv_event_t *)
{
  if (++s_step >= kStepCount)
  {
    close_overlay();
    return;
  }
  apply_color_step();
}

// ---------------- test dotyku ----------------

// Finger on the touch test: moves the marker under it and shows its coordinates.
void on_touch_pressing(lv_event_t *)
{
  lv_point_t p;
  lv_indev_get_point(lv_indev_active(), &p);
  lv_obj_set_pos(s_marker, p.x - lv_obj_get_width(s_marker) / 2, p.y - lv_obj_get_height(s_marker) / 2);
  lv_obj_remove_flag(s_marker, LV_OBJ_FLAG_HIDDEN);
  lv_label_set_text_fmt(s_coords, "x = %d   y = %d", static_cast<int>(p.x), static_cast<int>(p.y));
}

// "Zamknij" of the touch test.
void on_touch_close(lv_event_t *)
{
  close_overlay();
}

} // namespace

// Opens the colour test at its first plate (nothing when a test is already open).
void show_color_test()
{
  if (s_overlay != nullptr)
  {
    return;
  }
  s_step = 0;
  s_overlay = create_overlay();
  s_caption = lv_label_create(s_overlay);
  lv_obj_set_style_text_font(s_caption, theme::font_normal(), 0);
  lv_obj_align(s_caption, LV_ALIGN_BOTTOM_MID, 0, -theme::kTestEdgeInset);
  lv_obj_add_event_cb(s_overlay, on_color_click, LV_EVENT_CLICKED, nullptr);
  apply_color_step();
}

// Opens the touch test: hint, coordinates in the middle, hidden marker and the close button.
void show_touch_test()
{
  if (s_overlay != nullptr)
  {
    return;
  }
  s_overlay = create_overlay();
  lv_obj_set_style_bg_color(s_overlay, theme::bg(), 0);
  lv_obj_add_event_cb(s_overlay, on_touch_pressing, LV_EVENT_PRESSING, nullptr);

  lv_obj_t *hint = lv_label_create(s_overlay);
  lv_obj_set_style_text_color(hint, theme::text_muted(), 0);
  lv_label_set_text(hint, "Przesuwaj palcem po całym ekranie – znacznik powinien podążać za palcem.");
  lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, theme::kTestEdgeInset);

  s_coords = lv_label_create(s_overlay);
  lv_obj_set_style_text_font(s_coords, theme::font_title(), 0);
  lv_label_set_text(s_coords, "x = –   y = –");
  lv_obj_center(s_coords);

  s_marker = lv_obj_create(s_overlay);
  lv_obj_set_size(s_marker, theme::kTestMarkerSize, theme::kTestMarkerSize);
  lv_obj_set_style_radius(s_marker, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(s_marker, theme::accent(), 0);
  lv_obj_set_style_border_width(s_marker, 0, 0);
  lv_obj_remove_flag(s_marker, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(s_marker, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t *btn = lv_button_create(s_overlay);
  lv_obj_set_size(btn, theme::kTestButtonWidth, theme::kTestButtonHeight);
  lv_obj_align(btn, LV_ALIGN_BOTTOM_RIGHT, -theme::kTestEdgeInset, -theme::kTestEdgeInset);
  lv_obj_add_event_cb(btn, on_touch_close, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *label = lv_label_create(btn);
  lv_label_set_text(label, LV_SYMBOL_CLOSE " Zamknij");
  lv_obj_center(label);
}

} // namespace ui::service
