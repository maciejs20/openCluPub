// Source adapter of the SmartPanel screen (snap_source.h): each function picks the grenton (CLU image) or the tfbus
// (tfbus image) call under `if constexpr (kModule)`; the other branch is discarded, so each image links only its own
// source.  ui task only.

#include "ui/smartpanel/snap_source.h"

#include "grenton/grenton.h"
#include "grenton/smartpanel/smartpanel_api.h"
#include "oled_renderer.h"
#include "smartpanel_ui.h"
#include "tfbus/tfbus.h"

namespace ui::smartpanel::source
{

namespace
{

// The icon width the model was last told (kUnknownWidth: not yet) and the one the screen draws now.
constexpr int kUnknownWidth = -1;
int s_icon_w_told = kUnknownWidth;

// The configured key of `field` on the shown page of `snap` (CLU source): thermostat pages use the virtual buttons
// 101..104, buttons pages the button number of the page's object.
std::uint8_t clu_key_of_field(const ::smartpanel::SmartPanelSnap &snap, int field)
{
  const int page_nr = snap.panel.page_nr;
  const int page_idx = (page_nr >= 1 && page_nr <= 4) ? (page_nr - 1) : 0;
  if (snap.pages[page_idx].page_type == ::smartpanel::kPageTypeThermostats)
  {
    return smartpanel_ui::resolve_thermostat_button_nr(field);
  }
  return smartpanel_ui::resolve_button_nr(snap.pages[page_idx], field);
}

} // namespace

// The source's counter.
std::uint32_t snap_seq()
{
  if constexpr (kModule)
  {
    return tfbus::smart_panel_snap_seq();
  }
  else
  {
    return grenton::smart_panel_snap_seq();
  }
}

// The source's copy.
bool copy_snap(::smartpanel::SmartPanelSnap &snap)
{
  if constexpr (kModule)
  {
    return tfbus::copy_smart_panel_snap(snap);
  }
  else
  {
    return grenton::copy_smart_panel_snap(snap);
  }
}

// CLU source: the sign from the grenton status (Z-136; a lock time-out keeps the last decision, Z-152), the blink
// of the small crossed "CLU" of the thermostat page, and the FreeDraw time-out screen once the open OnDraw window ends
// with the link lost (7.0.6).
bool refresh_no_clu(::smartpanel::SmartPanelSnap &snap, std::uint32_t now_ms)
{
  if constexpr (kModule)
  {
    (void)snap;
    (void)now_ms;
    return false;
  }
  else
  {
    bool changed = false;
    const grenton::Snapshot gst = grenton::status();
    const bool no_clu = smartpanel_ui::show_no_clu_sign(gst.running, gst.lua_loaded);
    if (gst.read_ok && snap.no_clu_sign != no_clu)
    {
      snap.no_clu_sign = no_clu;
      changed = true;
    }
    if (snap.no_clu_sign)
    {
      const bool blink = smartpanel_ui::no_clu_blink_on(now_ms);
      if (blink != snap.no_clu_blink)
      {
        snap.no_clu_blink = blink;
        changed = true;
      }
    }
    const bool fd_screen = smartpanel_ui::freedraw_no_clu_screen(
        snap.no_clu_sign, snap.panel.freedraw_window_open, snap.panel.freedraw_window_end_ms, now_ms);
    if (fd_screen != snap.freedraw_no_clu_screen)
    {
      snap.freedraw_no_clu_screen = fd_screen;
      changed = true;
    }
    return changed;
  }
}

// Quarter + 1 for the module, the configured button for the CLU (0 without a snapshot).
std::uint8_t key_of_field(const ::smartpanel::SmartPanelSnap *snap, int field)
{
  if (field < 0 || field >= 4)
  {
    return 0;
  }
  if constexpr (kModule)
  {
    (void)snap;
    return static_cast<std::uint8_t>(field + 1);
  }
  else
  {
    return snap != nullptr ? clu_key_of_field(*snap, field) : 0;
  }
}

// Quarter key - 1 for the module, the button for the CLU.
bool post_key(std::uint8_t key, bool pressed, bool big_icon, std::uint32_t now_ms)
{
  if constexpr (kModule)
  {
    (void)big_icon;
    return key != 0 && tfbus::post_smartpanel_key(static_cast<std::uint8_t>(key - 1), pressed, now_ms);
  }
  else
  {
    (void)now_ms;
    return grenton::post_smartpanel_button(key, pressed, big_icon);
  }
}

// The swipe direction to the source.
bool post_gesture(std::uint8_t dir, std::uint32_t now_ms)
{
  if constexpr (kModule)
  {
    return tfbus::post_smartpanel_gesture(dir, now_ms);
  }
  else
  {
    (void)now_ms;
    return grenton::post_smartpanel_gesture(dir);
  }
}

// The touch to the source.
bool post_touch(std::uint32_t now_ms)
{
  if constexpr (kModule)
  {
    return tfbus::post_smartpanel_touch(now_ms);
  }
  else
  {
    (void)now_ms;
    return grenton::post_smartpanel_touch_presence();
  }
}

// CLU source only.
void note_dropped()
{
  if constexpr (!kModule)
  {
    grenton::note_smartpanel_input_dropped();
  }
}

// CLU source only.
void note_key_failed()
{
  if constexpr (!kModule)
  {
    grenton::note_smartpanel_key_failed();
  }
}

// Failed keys (CLU) or dropped inputs (module).
std::uint32_t key_fail_seq()
{
  if constexpr (kModule)
  {
    return tfbus::smartpanel_input_dropped();
  }
  else
  {
    return grenton::smartpanel_key_fail_seq();
  }
}

// Module source: the drawn width (0 = default icon, also off the thermostat page), posted when it differs from the
// one told; a refused post keeps the old value, so the next call posts again.
void report_icon_width(const ::smartpanel::SmartPanelSnap &snap, const smartpanel_oled::IconTable &icons)
{
  if constexpr (kModule)
  {
    const int w = snap.active_thermostat.valid ? smartpanel_oled::thermostat_custom_icon_width(snap, icons) : 0;
    const int clamped = w > UINT8_MAX ? UINT8_MAX : w;
    if (clamped != s_icon_w_told && tfbus::set_smartpanel_therm_icon_width(static_cast<std::uint8_t>(clamped)))
    {
      s_icon_w_told = clamped;
    }
  }
  else
  {
    (void)snap;
    (void)icons;
  }
}

// Not told yet.
void reset_icon_width()
{
  s_icon_w_told = kUnknownWidth;
}

} // namespace ui::smartpanel::source
