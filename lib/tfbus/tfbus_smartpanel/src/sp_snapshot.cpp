// SmartPanel snapshot (tfbus_smartpanel.h): fill() writes smartpanel::SmartPanelSnap, the struct the stage-4 renderer
// (lib/smartpanel/smartpanel_oled) and the LVGL screen read, from the module state.  Fields without a module source
// keep their struct defaults: PanelButtonSnap::blink_phase_ms (the module's LED phase is in led/led_on), and
// PanelSnap::page_ctrl_mode is the module's PageControlMode.  The free-draw list is copied only when its generation
// differs from the one in the snapshot (as smartpanel::snap_copy).
#include "tfbus_smartpanel.h"

#include <cstdio>
#include <cstring>

namespace tfbus::smartpanel
{

namespace
{

// Gesture bits of the shown gesture (`ui_draw_gesture` 0x6ee0 order: LEFT, RIGHT, UP, DOWN).
constexpr uint8_t kGestLeft = 0x08;
constexpr uint8_t kGestRight = 0x10;
constexpr uint8_t kGestUp = 0x02;
constexpr uint8_t kGestDown = 0x04;
// Snapshot gesture icon order 0 Up, 1 Down, 2 Left, 3 Right; the module's gesture icons are LEFT, RIGHT, UP, DOWN.
constexpr uint8_t kSnapFromModule[4] = {2, 3, 0, 1};
// LED mode bits (sp_leds.cpp).
constexpr uint8_t kBlinkOk = 0x01;
constexpr uint8_t kBlinkError = 0x08;
// Beep limit of `buzz_request`.
constexpr uint16_t kBeepMaxMs = 20000;

// Copies a module text into a snapshot text of `n` bytes (terminated).
void copy_text(char *dst, std::size_t n, const char *src, std::size_t src_n) noexcept
{
  std::size_t i = 0;
  for (; i + 1 < n && i < src_n && src[i] != 0; ++i)
  {
    dst[i] = src[i];
  }
  for (; i < n; ++i)
  {
    dst[i] = 0;
  }
}

// The LED of a button from the quarter LED that shows it.
void fill_led(::smartpanel::PanelButtonSnap &b, const detail::QuarterLed &l) noexcept
{
  using ::smartpanel::PanelLed;
  b.led_on = l.out == 2 || l.out == 3;
  if ((l.mode & kBlinkError) != 0)
  {
    b.led = PanelLed::BlinkError;
  }
  else if ((l.mode & kBlinkOk) != 0)
  {
    b.led = PanelLed::BlinkOk;
  }
  else
  {
    b.led = l.out == 3 ? PanelLed::Green : (l.out == 2 ? PanelLed::Red : PanelLed::Off);
  }
}

}  // namespace

// Every field the renderer reads, and the pin state of the four key LEDs the screen draws (A-117).
void Model::fill(::smartpanel::SmartPanelSnap &snap) const noexcept
{
  snap.valid = ui_stage_ == UiStage::Main;
  snap.button_count = detail::kButtons;
  snap.page_count = detail::kPages;
  fill_buttons(snap);
  fill_pages(snap);
  fill_panel(snap);
  fill_thermostat(snap);
  snap.no_clu_sign = clu_lost_;
  snap.no_clu_blink = noclu_blink_;
  snap.freedraw_no_clu_screen = page_state_ == detail::kStateTimeout;
  for (uint8_t q = 0; q < detail::kQuarters; ++q)
  {
    snap.quarter_led[q] = leds_[q].out;
  }
}

// Buttons 1..16: texts, mode, value, the LED of the quarter showing the button, the number.
void Model::fill_buttons(::smartpanel::SmartPanelSnap &snap) const noexcept
{
  for (uint8_t i = 0; i < detail::kButtons; ++i)
  {
    const detail::Button &m = buttons_[i];
    ::smartpanel::PanelButtonSnap &b = snap.buttons[i];
    b = ::smartpanel::PanelButtonSnap{};
    copy_text(b.label, sizeof(b.label), m.label.data(), m.label.size());
    copy_text(b.icon_a, sizeof(b.icon_a), m.icon_a.data(), m.icon_a.size());
    copy_text(b.icon_b, sizeof(b.icon_b), m.icon_b.data(), m.icon_b.size());
    b.mode = m.mode;
    b.value = m.value;
    b.button_nr = static_cast<uint8_t>(i + 1);
    for (uint8_t q = 0; q < detail::kQuarters; ++q)
    {
      if (quarter_button(static_cast<uint8_t>(q + 1)) == i + 1)
      {
        fill_led(b, leds_[q]);
        break;
      }
    }
  }
}

// Pages 1..4: type, name and the objects (button id as the decimal Object_X_Id text, name, custom icon).
void Model::fill_pages(::smartpanel::SmartPanelSnap &snap) const noexcept
{
  for (uint8_t i = 0; i < detail::kPages; ++i)
  {
    const detail::Page &m = pages_[i];
    ::smartpanel::PanelPageSnap &p = snap.pages[i];
    p = ::smartpanel::PanelPageSnap{};
    p.page_type = m.type;
    copy_text(p.page_name, sizeof(p.page_name), m.name.data(), m.name.size());
    for (uint8_t o = 0; o < detail::kObjects; ++o)
    {
      if (m.obj[o].id != 0)
      {
        std::snprintf(p.object_id[o], sizeof(p.object_id[o]), "%u", static_cast<unsigned>(m.obj[o].id));
      }
      copy_text(p.object_name[o], sizeof(p.object_name[o]), m.obj[o].name.data(), m.obj[o].name.size());
      copy_text(p.object_icon[o], sizeof(p.object_icon[o]), m.obj[o].icon.data(), m.obj[o].icon.size());
    }
  }
}

// PANEL state: page, display power and content, settings, cleaning, beep, the page / gesture hint, gesture icons
// and the free-draw window and list.
void Model::fill_panel(::smartpanel::SmartPanelSnap &snap) const noexcept
{
  ::smartpanel::PanelSnap &p = snap.panel;
  p.page_nr = page_nr_;
  p.display_on = oled_on_;
  p.display_mode = shown_free_draw_ ? 1 : 0;
  p.buttons_led_mode = cfg_.buttons_led_mode;
  p.page_ctrl_mode = cfg_.page_control_mode;
  p.cleaning_mode = clean_cnt_ != 0;
  p.beep_counter = beep_.count;
  p.beep_duration_ms = beep_.duration > kBeepMaxMs ? kBeepMaxMs : beep_.duration;
  p.gesture_sens = cfg_.gesture_sens;
  p.hint_kind = ::smartpanel::PageHintKind::None;
  p.hint_gesture_dir = 0;
  std::memset(p.hint_text, 0, sizeof(p.hint_text));
  if ((gesture_flags_ & (kGestLeft | kGestRight | kGestUp | kGestDown)) != 0)
  {
    p.hint_kind = ::smartpanel::PageHintKind::GestureIcon;
    p.hint_gesture_dir = (gesture_flags_ & kGestLeft) != 0    ? 2
                         : (gesture_flags_ & kGestRight) != 0 ? 3
                         : (gesture_flags_ & kGestUp) != 0    ? 0
                                                              : 1;
  }
  else if (page_state_ == detail::kStateHint && cfg_.page_display_mode == 1 && page_nr_ != 0)
  {
    p.hint_kind = ::smartpanel::PageHintKind::IconOrName;
    copy_text(p.hint_text, sizeof(p.hint_text), pages_[page_nr_ - 1].name.data(), pages_[page_nr_ - 1].name.size());
  }
  for (uint8_t i = 0; i < 4; ++i)
  {
    copy_text(p.gesture_icon[i], sizeof(p.gesture_icon[i]), gest_icons_[kSnapFromModule[i]].data(),
              gest_icons_[kSnapFromModule[i]].size());
  }
  p.freedraw_overflow = draw_overflow_;
  p.freedraw_window_open = fdraw_timer_.armed();
  p.freedraw_window_end_ms = fdraw_timer_.start + fdraw_timer_.period + 1;
  if (p.freedraw_gen != shown_gen_)
  {
    ::smartpanel::draw_list_copy(p.draw_list, shown_);
    p.freedraw_gen = shown_gen_;
  }
}

// The thermostat page view: the shown object, its values and the module's flags.
void Model::fill_thermostat(::smartpanel::SmartPanelSnap &snap) const noexcept
{
  ::smartpanel::ThermostatSnap &t = snap.active_thermostat;
  t = ::smartpanel::ThermostatSnap{};
  t.valid = therm_.shown;
  if (!therm_.shown)
  {
    return;
  }
  const detail::PageObject &o = pages_[therm_.page_idx % detail::kPages].obj[therm_.slot % detail::kObjects];
  copy_text(t.name, sizeof(t.name), o.name.data(), o.name.size());
  copy_text(t.custom_icon, sizeof(t.custom_icon), o.icon.data(), o.icon.size());
  t.slot_nr = static_cast<uint8_t>(therm_.slot + 1);
  t.show_dots = ::smartpanel::therm_named_count(therm_.named_mask) >= 2;
  t.complete = therm_.complete;
  t.state_on = therm_.v.state_on;
  t.mode = therm_.v.mode;
  t.curr = therm_.v.curr;
  t.setpoint = therm_.v.setpoint;
  t.ac_icon = therm_.v.ac_icon;
}

}  // namespace tfbus::smartpanel
