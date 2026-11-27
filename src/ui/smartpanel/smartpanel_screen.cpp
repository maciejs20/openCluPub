// Purpose: full-screen SmartPanel simulation view.
// Displays the background skin, OLED canvas (scaled 3x), 4 button LEDs,
// and processes touch gestures and button presses.
//
// Source (snap_source.h): the Lua PANEL objects of the CLU image or the SMART_PANEL_FM_4 module model of the tfbus
// image (stage 1d-3, A-117).  With the module the touch fields are the module's four quarters, the LEDs show the
// model's key LEDs (no press flash of the screen) and the no-CLU sign comes from the model.
//
// Geometry comes from smartpanel_ui::make_geometry() with board::kLcdWidth/Height and the OLED
// frame size (Z-137); a static_assert checks its invariants at compile time.
//
// Press feedback (Z-139, operator observation 2026-10-12):
//   - On a button/thermostat press, the field LED flashes bright green for
//     cfg::kSmartPanelPressFlashMs, then returns to the resolved colour.
//   - There is no field shade on a press (removed by the operator decision 2026-10-12, Z-145):
//     the LED flash is the only press feedback.
// Failed key action (own addition, operator 2026-10-15, docs/odstepstwa.md): a red frame around the whole
// screen for cfg::kSmartPanelErrorFrameMs when a press does not reach Lua or its key handler fails; with the module
// source when a touch input was dropped (queue full).
//
// Only called from the ui task (LVGL requirement).

#include "ui/smartpanel/smartpanel_screen.h"
#include "ui/service/main_screen.h"
#include "ui/smartpanel/background.h"
#include "smartpanel_ui.h"
#include "oled_renderer.h"
#include "oled_canvas.h"
#include "smartpanel_skins.h"
#include "panel_icons.h" // committed open icons (Font Awesome Free), scripts/gen/open_panel_icons.py
#include "bsp/board.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/psram.h"
#include "app/app_config.h"
#include "assets/assets.h"
#include "ui/theme.h"
#include "ui/smartpanel/snap_source.h"
#include <lvgl.h>
#include <Arduino.h>
#include <atomic>
#include <new>
#include <cstring>

namespace ui::smartpanel
{

namespace
{
constexpr const char *kTag = "sp_screen";

// ---------------------------------------------------------------------------
// OLED scaling constants

constexpr int kOledScaledW = 384;
constexpr int kOledScaledH = 192;
constexpr int kOledFramePad = 6;
constexpr int kOledFrameW = kOledScaledW + kOledFramePad * 2;
constexpr int kOledFrameH = kOledScaledH + kOledFramePad * 2;

// ---------------------------------------------------------------------------
// Screen geometry (photo percentages in smartpanel_ui::make_geometry(), Z-130/Z-137).

constexpr int kScreenW = static_cast<int>(board::kLcdWidth);
constexpr int kScreenH = static_cast<int>(board::kLcdHeight);
constexpr smartpanel_ui::Geometry kGeo = smartpanel_ui::make_geometry(kScreenW, kScreenH, kOledFrameW, kOledFrameH);
static_assert(smartpanel_ui::geometry_valid(kGeo), "SmartPanel geometry breaks its invariants");

// LED top-left corners per field: 0 = top-left, 1 = top-right, 2 = bottom-left, 3 = bottom-right.
constexpr int kLedPositions[4][2] = {
  { kGeo.led_side_margin,                       kGeo.led_top_y },
  { kScreenW - kGeo.led_side_margin - kGeo.led_w, kGeo.led_top_y },
  { kGeo.led_side_margin,                       kGeo.led_bot_y },
  { kScreenW - kGeo.led_side_margin - kGeo.led_w, kGeo.led_bot_y },
};

// ---------------------------------------------------------------------------
// LVGL objects

// Background image.
static lv_obj_t *s_bg_img = nullptr;
static lv_image_dsc_t s_bg_dsc;
static uint32_t s_last_bg_gen = 0;
static char s_last_requested_skin[16] = "";

// OLED display: 384×192 RGB565 buffer (s_oled_buf, PSRAM) and the 384×192 8-bit intensity buffer
// (s_oled_hires_buf, PSRAM) used by HiResCanvas.  The canvas is constructed on-the-fly per render.
static lv_obj_t *s_oled_frame = nullptr;
static lv_obj_t *s_oled_img = nullptr;
static lv_image_dsc_t s_oled_dsc;
static uint16_t *s_oled_buf = nullptr;
static std::uint8_t *s_oled_hires_buf = nullptr;
// A screen buffer got no PSRAM (fault display.spNoMemory): written by the ui task, read by the app loop.  SRAM.
static std::atomic<bool> s_no_memory{false};
static smartpanel_oled::PanelIconTable s_icon_table;

// True after the first OLED render since screen creation: used to log the first-render duration
// once so the operator can verify it is well below 100 ms (CLAUDE.md §8).
static bool s_first_render_logged = false;

// LEDs and separator bands (centre lines and their side shades, smartpanel_ui::separator_bands()).
static lv_obj_t *s_led_objs[4] = {};
static lv_obj_t *s_sep_bands[smartpanel_ui::kSepBandCount] = {};

// Snapshot state cache and sequence tracking (allocated in PSRAM).
static ::smartpanel::SmartPanelSnap *s_snap = nullptr;
static uint32_t s_last_snap_seq = 0;

// Skin of the last 1 s refresh: the fast tick reads it instead of copying the settings every pass.
// Points into the static skin table (never freed).
static const smartpanel_skins::SkinSpec *s_skin = nullptr;
static smartpanel_ui::FeedbackWindow s_beep;
// Beep counter: last value seen; FeedbackWindow starts when the counter changes.
static std::uint32_t s_last_beep_counter = 0u;
static uint32_t s_last_frame_color = 0;

// Per-LED colour cache: LVGL style is only set when the value changes (A2).
static uint32_t s_last_led_colors[4] = { UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX };

// Last skin id applied for separator style (R2: style only on skin change).
static char s_last_sep_skin_id[16] = "";

// Press feedback per field (Z-139): LED flash windows.
static smartpanel_ui::FeedbackWindow s_led_flash[4];


// False until the first snapshot after screen creation: the beep counter is then only taken over,
// so creating the screen or reloading the script does not flash the frame.
static bool s_beep_synced = false;

// A snapshot change not yet rendered on the OLED (kept while cleaning mode blocks the refresh).
static bool s_oled_render_pending = false;

// assets::generation() seen by the last refresh: a new value (an uploaded image put into use) re-renders the OLED
// with its hi-res fonts and reloads the skin from it.
static std::uint32_t s_assets_generation = 0;

// Red error frame on top of the view and its timing (failed key action, operator 2026-10-15).
static lv_obj_t *s_err_frame = nullptr;
static smartpanel_ui::ErrorFrame s_err;
static bool s_err_shown = false;
constexpr int kErrFrameBorderW = 6;

// Touch tracking state (Z-127).
static smartpanel_ui::TouchStateMachine s_touch_sm;

// Key releases the input queue refused; posted again on the next ui loop (Z-155).
static smartpanel_ui::PendingReleases s_pending_releases;

// Posts the waiting releases in order (ui task); stops at the first one the queue still refuses.
void flush_pending_releases()
{
  s_pending_releases.flush([](std::uint8_t key) { return source::post_key(key, false, false, millis()); });
}

// Handles an input the queue refused: a release waits for a retry, anything else is counted as lost on
// the dashboard (smartpanel_ui::post_failed, Z-155).  Ui task.
void note_post_failed(smartpanel_ui::PostedInput kind, std::uint8_t button_nr)
{
  if (smartpanel_ui::post_failed(s_pending_releases, kind, button_nr))
  {
    source::note_dropped();
  }
  // A press the queue refused never reaches Lua: failed key action (red frame).
  if (smartpanel_ui::key_failure_raises_frame(kind))
  {
    source::note_key_failed();
  }
}

// Shows or hides the red error frame from the failure sequence of the source; LVGL only on a change.
// Ui task.
void update_error_frame()
{
  if (s_err_frame == nullptr)
  {
    return;
  }
  const bool show = s_err.update(millis(), source::key_fail_seq(), cfg::kSmartPanelErrorFrameMs);
  if (show == s_err_shown)
  {
    return;
  }
  s_err_shown = show;
  if (show)
  {
    lv_obj_remove_flag(s_err_frame, LV_OBJ_FLAG_HIDDEN);
  }
  else
  {
    lv_obj_add_flag(s_err_frame, LV_OBJ_FLAG_HIDDEN);
  }
}

// Posts a key press or release; waiting releases go first so the script never sees them out of
// order: while some still wait after the flush, the new key event is handled as refused (A6-06).  Ui task.
void post_button(std::uint8_t button_nr, bool pressed)
{
  flush_pending_releases();
  const smartpanel_ui::PostedInput kind =
      pressed ? smartpanel_ui::PostedInput::Press : smartpanel_ui::PostedInput::Release;
  if (smartpanel_ui::key_post_must_wait(s_pending_releases.size(), kind))
  {
    note_post_failed(kind, button_nr);
    return;
  }
  // A thermostat press tells the CLU source whether the page shows a big custom icon (every click then raises
  // OnThermXModeButtonClick); the icon table lives here.  The module source has no virtual thermostat keys.
  const bool therm = !source::kModule && button_nr >= smartpanel_ui::kThermostatButtonMode &&
                     button_nr <= smartpanel_ui::kThermostatButtonPlus;
  const bool big_icon =
      pressed && therm && s_snap != nullptr && smartpanel_oled::thermostat_big_icon(*s_snap, s_icon_table);
  if (!source::post_key(button_nr, pressed, big_icon, millis()))
  {
    note_post_failed(kind, button_nr);
  }
}

// Posts a gesture after the waiting releases.  Ui task.
void post_gesture(std::uint8_t gesture_dir)
{
  flush_pending_releases();
  if (!source::post_gesture(gesture_dir, millis()))
  {
    note_post_failed(smartpanel_ui::PostedInput::Gesture, 0);
  }
}

// Posts a touch presence after the waiting releases.  Ui task.
void post_touch_presence()
{
  flush_pending_releases();
  if (!source::post_touch(millis()))
  {
    note_post_failed(smartpanel_ui::PostedInput::Presence, 0);
  }
}

// Initializes the background image descriptor for RGB565.
void setup_bg_dsc()
{
  s_bg_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
  s_bg_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
  s_bg_dsc.header.flags = 0;
  s_bg_dsc.header.w = board::kLcdWidth;
  s_bg_dsc.header.h = board::kLcdHeight;
  s_bg_dsc.header.stride = board::kLcdWidth * sizeof(uint16_t);
  s_bg_dsc.data_size = board::kLcdWidth * board::kLcdHeight * sizeof(uint16_t);
  s_bg_dsc.data = nullptr;
}

// Initializes the scaled OLED image descriptor for RGB565.
void setup_oled_dsc()
{
  s_oled_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
  s_oled_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
  s_oled_dsc.header.flags = 0;
  s_oled_dsc.header.w = kOledScaledW;
  s_oled_dsc.header.h = kOledScaledH;
  s_oled_dsc.header.stride = kOledScaledW * sizeof(uint16_t);
  s_oled_dsc.data_size = kOledScaledW * kOledScaledH * sizeof(uint16_t);
  s_oled_dsc.data = reinterpret_cast<const uint8_t *>(s_oled_buf);
}

// Returns true while StartCleaningMode blocks the panel: no press feedback and no OLED refresh
// (manual: "block the operation of buttons, gestures and screen refresh").
bool cleaning_active()
{
  return s_snap != nullptr && s_snap->panel.cleaning_mode;
}

// Swipe threshold for the current PANEL GestureSens (16), hypothesis Z-144.
int swipe_threshold()
{
  const int sens = (s_snap != nullptr) ? s_snap->panel.gesture_sens : 2;
  return smartpanel_ui::map_gesture_sens_to_threshold(sens, cfg::kSmartPanelSwipeThresholdLowPx,
                                                      cfg::kSmartPanelSwipeThresholdMidPx,
                                                      cfg::kSmartPanelSwipeThresholdHighPx);
}

// Handles the LV_EVENT_PRESSED event: resolves the key of the touched field (snap_source.h: the configured button of
// the CLU source, the quarter of the module) and starts the state machine.
// display_on removed (Z-138): the SmartPanel view is only shown when the LCD is active.
void handle_pressed(lv_point_t pt)
{
  const int field_idx = smartpanel_ui::field_index_at(pt.x, pt.y, kScreenW, kScreenH);
  const uint8_t btn_nr = source::key_of_field(s_snap, field_idx);

  // The LED of a configured button lights once its press is decided (Z-139, A-39); never while cleaning.  The module
  // source draws the model's key LEDs only (its own press feedback), so the screen lights none.
  const int led_field = (!source::kModule && btn_nr > 0 && !cleaning_active()) ? field_idx : -1;

  const smartpanel_ui::TouchStateMachine::Output out =
      s_touch_sm.handle_pressed(pt.x, pt.y, millis(), btn_nr, led_field);
  if (out.send_touch_presence)
  {
    post_touch_presence();
  }
}

// Handles the LV_EVENT_PRESSING event: detects swipe or tap decision.
void handle_pressing(lv_point_t pt)
{
  const smartpanel_ui::TouchStateMachine::Output out = s_touch_sm.handle_pressing(
      pt.x, pt.y, millis(), swipe_threshold(), cfg::kSmartPanelTapDecisionMs, cfg::kSmartPanelTapSlopPx);
  if (out.send_press && out.button_nr > 0)
  {
    LOGI(kTag, "button pressed (decision): button %u", out.button_nr);
    post_button(out.button_nr, true);
  }
}

// Handles the LV_EVENT_RELEASED event: posts press/release or gesture.
void handle_released(lv_point_t pt)
{
  const smartpanel_ui::TouchStateMachine::Output out = s_touch_sm.handle_released(
      pt.x, pt.y, millis(), swipe_threshold(), cfg::kSmartPanelTapSlopPx);
  // The LED of a decided press stays bright for kSmartPanelPressFlashMs after the release.
  if (out.flash_field >= 0)
  {
    s_led_flash[out.flash_field].start(millis(), cfg::kSmartPanelPressFlashMs);
  }
  if (out.send_press && out.button_nr > 0)
  {
    LOGI(kTag, "button pressed (on release): button %u", out.button_nr);
    post_button(out.button_nr, true);
  }
  if (out.send_release && out.button_nr > 0)
  {
    LOGI(kTag, "button released: button %u", out.button_nr);
    post_button(out.button_nr, false);
  }
  if (out.send_gesture)
  {
    LOGI(kTag, "gesture detected: %u", static_cast<unsigned>(out.gesture_dir));
    post_gesture(static_cast<uint8_t>(out.gesture_dir));
  }
}

// millis() of the SmartPanel view's first start (0 = not yet): the start of the start-up hold window.
static uint32_t s_view_first_ms = 0;
// millis() when the current touch started and whether it belongs to the start-up hold window (no key events).
static uint32_t s_press_start_ms = 0;
static bool s_boot_touch = false;

// Start-up service hold (smartpanel_ui::boot_hold_step()): true when the touch event `code` is taken by it (no key
// event); opens the service view once the touch is held long enough.  ui task.
bool boot_hold_takes(lv_event_code_t code)
{
  const uint32_t now = millis();
  if (code == LV_EVENT_PRESSED)
  {
    s_press_start_ms = now;
    s_boot_touch = smartpanel_ui::boot_hold_step(now, now, s_view_first_ms, cfg::kServiceBootWindowMs,
                                                 cfg::kServiceBootHoldMs) != smartpanel_ui::BootHold::Pass;
    return s_boot_touch;
  }
  if (!s_boot_touch)
  {
    return false;
  }
  if (code == LV_EVENT_RELEASED)
  {
    s_boot_touch = false;
  }
  else if (smartpanel_ui::boot_hold_step(s_press_start_ms, now, s_view_first_ms, cfg::kServiceBootWindowMs,
                                         cfg::kServiceBootHoldMs) == smartpanel_ui::BootHold::OpenService)
  {
    ui::service::request_service_view();
  }
  return true;
}

// Dispatches raw LVGL touch events to the appropriate handler (Z-127); a touch of the start-up hold sends no key.
void on_screen_touch(lv_event_t *e)
{
  lv_indev_t *indev = lv_indev_active();
  if (indev == nullptr)
  {
    return;
  }
  lv_point_t pt;
  lv_indev_get_point(indev, &pt);

  const lv_event_code_t code = lv_event_get_code(e);
  if (boot_hold_takes(code))
  {
    return;
  }
  if (code == LV_EVENT_PRESSED)
  {
    handle_pressed(pt);
  }
  else if (code == LV_EVENT_PRESSING)
  {
    handle_pressing(pt);
  }
  else if (code == LV_EVENT_RELEASED)
  {
    handle_released(pt);
  }
}

// The colour of LED `i`: the model's key LED of quarter i (module source, A-117), else the LED of the button the field
// shows with the location mode and the press flash (CLU source).
smartpanel_skins::Color24 led_color(const smartpanel_skins::SkinSpec &skin, int page_idx, int i, uint32_t now)
{
  if constexpr (source::kModule)
  {
    (void)page_idx;
    (void)now;
    return smartpanel_ui::quarter_led_color(s_snap->quarter_led[i], skin);
  }
  else
  {
    const uint8_t btn_nr = smartpanel_ui::resolve_button_nr(s_snap->pages[page_idx], i);
    const ::smartpanel::PanelButtonSnap *btn_p = smartpanel_oled::find_button_by_nr(*s_snap, btn_nr);
    ::smartpanel::PanelButtonSnap btn_snap;
    bool found = false;
    if (btn_p != nullptr)
    {
      btn_snap = *btn_p;
      found = true;
    }

    const smartpanel_skins::Color24 resolved = smartpanel_ui::resolve_led_color(
        btn_snap,
        found,
        s_snap->panel.buttons_led_mode,
        skin);

    // Press flash over the resolved colour (Z-139).
    return smartpanel_ui::resolve_led_color_with_flash(
        resolved, smartpanel_ui::press_led_on(i, s_touch_sm.held_led_field(), s_led_flash[i].active(now)), skin);
  }
}

// Updates the 4 corner LED objects (led_color()); LVGL only on a change.
void update_leds(const smartpanel_skins::SkinSpec &skin, int page_idx)
{
  if (s_snap == nullptr)
  {
    return;
  }

  const uint32_t now = millis();

  for (int i = 0; i < 4; ++i)
  {
    if (s_led_objs[i] == nullptr)
    {
      continue;
    }
    const smartpanel_skins::Color24 col = led_color(skin, page_idx, i, now);

    // Set LVGL style only when the colour changes (A2: cache avoids re-invalidating every pass).
    if (col != s_last_led_colors[i])
    {
      s_last_led_colors[i] = col;
      lv_obj_set_style_bg_color(s_led_objs[i], lv_color_hex(col), 0);
    }
  }
}

// Updates the OLED frame color and re-renders the OLED framebuffer if changed.
void update_oled(const smartpanel_skins::SkinSpec &skin, bool snap_changed)
{
  if (s_snap == nullptr)
  {
    return;
  }

  // Beep handling: start a FeedbackWindow on each SetBeep counter increment, with the duration of
  // that call (beep_duration_ms, 1–2000 ms per XML).  The first snapshot after screen creation only
  // takes the counter over, and a smaller counter (script reload) is not a beep.
  if (s_snap->panel.beep_counter != s_last_beep_counter)
  {
    if (s_beep_synced && s_snap->panel.beep_counter > s_last_beep_counter)
    {
      s_beep.start(millis(), s_snap->panel.beep_duration_ms);
    }
    s_last_beep_counter = s_snap->panel.beep_counter;
  }
  s_beep_synced = true;

  // The window starts closed, so an unset deadline does not light the frame after 24.8 days.
  const bool beep_active = s_beep.active(millis());
  const smartpanel_skins::Color24 frame_col = beep_active ? theme::kSmartPanelBeepFrame : skin.oled_frame;

  if (s_oled_frame != nullptr && frame_col != s_last_frame_color)
  {
    s_last_frame_color = frame_col;
    lv_obj_set_style_bg_color(s_oled_frame, lv_color_hex(frame_col), 0);
  }

  // StartCleaningMode blocks the screen refresh (manual l. 1373): keep the last image and render the
  // pending change once cleaning ends.
  if (snap_changed)
  {
    s_oled_render_pending = true;
  }
  if (s_oled_render_pending && !cleaning_active() && s_oled_buf != nullptr && s_oled_hires_buf != nullptr)
  {
    s_oled_render_pending = false;
    // Render into the hi-res intensity buffer then convert to RGB565.
    smartpanel_oled::HiResCanvas hires(s_oled_hires_buf);
    const uint32_t t0 = millis();
    // The hi-res glyphs are read through the assets mapping: an upload of the partition waits until this render
    // has left the reader gate before it unmaps (Z-188).  Refused or not, the render runs (fonts then cleared).
    const assets::ReadGuard mapped_fonts;
    smartpanel_oled::render(*s_snap, s_icon_table, static_cast<smartpanel_oled::Canvas &>(hires));
    hires.to_rgb565(s_oled_buf, kOledScaledW);
    // Log the first-render duration once so the operator can verify it is well below 100 ms.
    if (!s_first_render_logged)
    {
      s_first_render_logged = true;
      LOGI(kTag, "first OLED hi-res render: %u ms", static_cast<unsigned>(millis() - t0));
    }
    if (s_oled_img != nullptr)
    {
      lv_obj_invalidate(s_oled_img);
    }
  }
}

// Lays out and styles the separator bands for `skin` (operator 2026-10-16: centre line plus a soft shade on both
// sides): the line is a solid rectangle, each shade a two-stop gradient from the skin's shade opacity at the line to
// transparent at its far edge.  A band of thickness 0, or a skin without a separator colour, is hidden.  ui task
// only; the bands must exist.
void apply_separators(const smartpanel_skins::SkinSpec &skin)
{
  smartpanel_ui::SepBand bands[smartpanel_ui::kSepBandCount];
  smartpanel_ui::separator_bands(kGeo, skin.sep_line_w, skin.sep_shade_w, bands);
  for (int i = 0; i < smartpanel_ui::kSepBandCount; ++i)
  {
    lv_obj_t *obj = s_sep_bands[i];
    const smartpanel_ui::SepBand &b = bands[i];
    if (obj == nullptr)
    {
      continue; // the view was destroyed
    }
    if (skin.separator == 0 || b.w <= 0 || b.h <= 0)
    {
      lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_pos(obj, b.x, b.y);
    lv_obj_set_size(obj, b.w, b.h);
    if (b.kind == smartpanel_ui::SepBandKind::Line)
    {
      lv_obj_set_style_bg_color(obj, lv_color_hex(skin.separator), 0);
      lv_obj_set_style_bg_grad_dir(obj, LV_GRAD_DIR_NONE, 0);
      continue;
    }
    // Shade: the gradient runs across the band (x for a vertical segment, y for a horizontal one); its start is the
    // left / top edge, so the band before the line fades in towards it and the band after fades out away from it.
    const bool before = b.kind == smartpanel_ui::SepBandKind::ShadeBefore;
    const lv_color_t shade = lv_color_hex(skin.sep_shade);
    lv_obj_set_style_bg_color(obj, shade, 0);
    lv_obj_set_style_bg_grad_color(obj, shade, 0);
    lv_obj_set_style_bg_grad_dir(obj, b.vertical ? LV_GRAD_DIR_HOR : LV_GRAD_DIR_VER, 0);
    const lv_opa_t at_line = static_cast<lv_opa_t>(skin.sep_shade_opa);
    lv_obj_set_style_bg_main_opa(obj, before ? static_cast<lv_opa_t>(LV_OPA_TRANSP) : at_line, 0);
    lv_obj_set_style_bg_grad_opa(obj, before ? at_line : static_cast<lv_opa_t>(LV_OPA_TRANSP), 0);
  }
}

// Refreshes the skin background image; `reload` asks for the skin again although its id did not change (an uploaded
// assets image may hold another JPEG under the same name).
void update_background(const settings::Settings &s, bool reload)
{
  if (reload)
  {
    // Release then request: the background manager takes a repeated id as no change.
    smartpanel::request_skin(nullptr);
  }
  // A skin change or a reload clears the image source at once (Z-126 invariant: the image never shows a buffer that
  // is being written; the background manager decodes the new image into the same buffer, UI-3).  The source comes
  // back with BgStep::Apply when the requested generation is ready.
  if (reload || std::strcmp(s_last_requested_skin, s.smartpanel_skin) != 0)
  {
    LOGI(kTag, "skin '%s' -> '%s'%s, clearing source", s_last_requested_skin, s.smartpanel_skin,
         reload ? " (reload)" : "");
    // Only an image that has a source is cleared: lv_image_set_src(nullptr) on an empty image warns
    // "unknown image type" (the first call after start always sees a "change" from "").
    if (s_bg_img != nullptr && lv_image_get_src(s_bg_img) != nullptr)
    {
      lv_image_set_src(s_bg_img, nullptr);
    }
    s_bg_dsc.data = nullptr;
    std::strncpy(s_last_requested_skin, s.smartpanel_skin, sizeof(s_last_requested_skin) - 1);
    s_last_requested_skin[sizeof(s_last_requested_skin) - 1] = '\0';
  }

  smartpanel::request_skin(s.smartpanel_skin);

  uint32_t ready_gen = 0;
  uint32_t req_gen = 0;
  uint16_t *buf = nullptr;
  const bool read_ok = smartpanel::get_ready_buffer(buf, ready_gen, req_gen);
  const bool shown = s_bg_img != nullptr && lv_image_get_src(s_bg_img) != nullptr;
  // Every set or clear of the full-screen source redraws the whole screen: only on a real change (Z-200); a
  // lock timeout used to clear the background (full redraw, skin lost until the next skin change).
  switch (smartpanel_ui::background_step(read_ok, buf != nullptr, ready_gen, req_gen, s_last_bg_gen, shown))
  {
  case smartpanel_ui::BgStep::Apply:
    s_last_bg_gen = ready_gen;
    s_bg_dsc.data = reinterpret_cast<const uint8_t *>(buf);
    if (s_bg_img != nullptr)
    {
      LOGI(kTag, "applying ready skin background (gen %u)", static_cast<unsigned>(ready_gen));
      lv_image_set_src(s_bg_img, &s_bg_dsc);
    }
    break;
  case smartpanel_ui::BgStep::Clear:
    s_bg_dsc.data = nullptr;
    if (s_bg_img != nullptr)
    {
      lv_image_set_src(s_bg_img, nullptr);
    }
    break;
  case smartpanel_ui::BgStep::Keep:
    break;
  }
}

} // namespace

// Builds the SmartPanel screen view and registers touch handlers.
void smartpanel_screen_create()
{
  LOGI(kTag, "creating SmartPanel full-screen simulation view");
  // The start-up hold window counts from the first start of the view only (not after a switch back from service).
  if (s_view_first_ms == 0)
  {
    s_view_first_ms = millis() | 1u;
  }
  lv_obj_t *scr = lv_screen_active();
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  // Allocate 3x scaled OLED RGB565 buffer in PSRAM once if not yet allocated.
  if (s_oled_buf == nullptr)
  {
    const size_t oled_bytes = kOledScaledW * kOledScaledH * sizeof(uint16_t);
    s_oled_buf = static_cast<uint16_t *>(psram::allocate(oled_bytes, "sp_oled_scaled", kTag));
    if (s_oled_buf != nullptr)
    {
      std::memset(s_oled_buf, 0, oled_bytes);
    }
    else
    {
      LOGE(kTag, "failed to allocate OLED RGB565 buffer in PSRAM");
      s_no_memory.store(true, std::memory_order_relaxed);
    }
  }

  // Allocate snapshot storage and hi-res intensity buffer in PSRAM.
  if (s_snap == nullptr)
  {
    s_snap = static_cast<::smartpanel::SmartPanelSnap *>(
        psram::allocate(sizeof(::smartpanel::SmartPanelSnap), "sp_snap_ui", kTag));
    if (s_snap != nullptr)
    {
      new (s_snap) ::smartpanel::SmartPanelSnap{};
    }
    else
    {
      // psram::allocate does not log; without the snapshot the screen shows nothing of the panel.
      LOGE(kTag, "no memory for the snapshot (%u B)", static_cast<unsigned>(sizeof(::smartpanel::SmartPanelSnap)));
      s_no_memory.store(true, std::memory_order_relaxed);
    }
  }
  if (s_oled_hires_buf == nullptr)
  {
    // 384×192 = 73728 bytes (8-bit intensity, PSRAM).
    s_oled_hires_buf = static_cast<std::uint8_t *>(
        psram::allocate(smartpanel_oled::kHiResBufBytes, "sp_oled_hires", kTag));
    if (s_oled_hires_buf != nullptr)
    {
      std::memset(s_oled_hires_buf, 0, smartpanel_oled::kHiResBufBytes);
    }
    else
    {
      LOGE(kTag, "failed to allocate OLED hi-res intensity buffer in PSRAM");
      s_no_memory.store(true, std::memory_order_relaxed);
    }
  }

  // Set up image descriptors.
  setup_bg_dsc();
  setup_oled_dsc();

  const settings::Settings s = config_store::get();
  const smartpanel_skins::SkinSpec *skin = smartpanel_skins::skin_for_id(s.smartpanel_skin);

  // Background image object.
  s_bg_img = lv_image_create(scr);
  lv_obj_set_size(s_bg_img, board::kLcdWidth, board::kLcdHeight);
  lv_obj_align(s_bg_img, LV_ALIGN_TOP_LEFT, 0, 0);

  // Separator bands: four segments interrupted by the OLED frame (Z-130), each a centre line and two shades.
  // Created before the OLED frame so the frame covers their ends; laid out and styled per skin.
  for (int i = 0; i < smartpanel_ui::kSepBandCount; ++i)
  {
    s_sep_bands[i] = lv_obj_create(scr);
    lv_obj_remove_flag(s_sep_bands[i], LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_sep_bands[i], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_border_width(s_sep_bands[i], 0, 0);
    lv_obj_set_style_radius(s_sep_bands[i], 0, 0);
  }
  apply_separators(*skin);

  // Centered OLED frame container.
  s_oled_frame = lv_obj_create(scr);
  lv_obj_set_size(s_oled_frame, kOledFrameW, kOledFrameH);
  lv_obj_align(s_oled_frame, LV_ALIGN_CENTER, 0, 0);
  lv_obj_set_style_radius(s_oled_frame, 4, 0);
  lv_obj_set_style_pad_all(s_oled_frame, kOledFramePad, 0);
  lv_obj_set_style_border_width(s_oled_frame, 0, 0);
  lv_obj_set_style_bg_color(s_oled_frame, lv_color_hex(skin->oled_frame), 0);
  lv_obj_remove_flag(s_oled_frame, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(s_oled_frame, LV_OBJ_FLAG_CLICKABLE); // Z-127

  // OLED display image inside frame.
  s_oled_img = lv_image_create(s_oled_frame);
  lv_obj_set_size(s_oled_img, kOledScaledW, kOledScaledH);
  lv_obj_align(s_oled_img, LV_ALIGN_CENTER, 0, 0);
  if (s_oled_dsc.data != nullptr)
  {
    lv_image_set_src(s_oled_img, &s_oled_dsc);
  }
  lv_obj_remove_flag(s_oled_img, LV_OBJ_FLAG_CLICKABLE); // Z-127

  // 4 corner LEDs (rectangles, Z-130).
  for (int i = 0; i < 4; ++i)
  {
    s_led_objs[i] = lv_obj_create(scr);
    lv_obj_set_size(s_led_objs[i], kGeo.led_w, kGeo.led_h);
    lv_obj_set_pos(s_led_objs[i], kLedPositions[i][0], kLedPositions[i][1]);
    lv_obj_set_style_radius(s_led_objs[i], 0, 0);
    lv_obj_set_style_border_width(s_led_objs[i], 0, 0);
    lv_obj_set_style_bg_color(s_led_objs[i], lv_color_hex(skin->led_off), 0);
    lv_obj_remove_flag(s_led_objs[i], LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_led_objs[i], LV_OBJ_FLAG_CLICKABLE); // Z-127
  }

  // Red error frame: last child, so it is drawn on top; border only, no fill, not clickable.
  s_err_frame = lv_obj_create(scr);
  lv_obj_set_size(s_err_frame, board::kLcdWidth, board::kLcdHeight);
  lv_obj_set_pos(s_err_frame, 0, 0);
  lv_obj_set_style_radius(s_err_frame, 0, 0);
  lv_obj_set_style_bg_opa(s_err_frame, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_color(s_err_frame, theme::error(), 0);
  lv_obj_set_style_border_width(s_err_frame, kErrFrameBorderW, 0);
  lv_obj_remove_flag(s_err_frame, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(s_err_frame, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(s_err_frame, LV_OBJ_FLAG_HIDDEN);
  // Failures from before the view was opened never show.
  s_err.sync(source::key_fail_seq());
  s_err_shown = false;

  // Touch listener on the full screen (Z-127).
  lv_obj_add_event_cb(scr, on_screen_touch, LV_EVENT_PRESSED, nullptr);
  lv_obj_add_event_cb(scr, on_screen_touch, LV_EVENT_PRESSING, nullptr);
  lv_obj_add_event_cb(scr, on_screen_touch, LV_EVENT_RELEASED, nullptr);

  // Reset state tracking.
  s_last_bg_gen = 0;
  s_last_snap_seq = 0;
  s_touch_sm.reset();
  s_last_requested_skin[0] = '\0';
  s_last_frame_color = skin->oled_frame;
  // Empty id: the first refresh applies the separator style.
  s_last_sep_skin_id[0] = '\0';
  s_beep.reset();
  s_beep_synced = false;
  s_oled_render_pending = true;
  s_first_render_logged = false;
  s_assets_generation = assets::generation();
  // The module is told the thermostat icon width again from the first snapshot of the view.
  source::reset_icon_width();
  for (int i = 0; i < 4; ++i)
  {
    // New LED objects carry led_off from creation; the cache must not skip their first colour.
    s_last_led_colors[i] = UINT32_MAX;
    s_led_flash[i].reset();
  }

  // Initial refresh.
  smartpanel_screen_refresh();
}

// Removes the screen touch callbacks, releases a held key and resets touch state; forgets the view objects.
// Call before lv_obj_clean() when switching away from the SmartPanel view (Z-127).
void smartpanel_screen_destroy()
{
  LOGI(kTag, "destroying SmartPanel screen callbacks");
  lv_obj_t *scr = lv_screen_active();
  if (scr != nullptr)
  {
    // All three registrations (PRESSED, PRESSING, RELEASED) go: lv_obj_remove_event_cb removes only the first match,
    // and the screen survives lv_obj_clean, so a later create would add them again (UI-4).
    lv_obj_remove_event_cb_with_user_data(scr, on_screen_touch, nullptr);
  }
  // A key held across the view switch gets its release, or the script keeps it pressed (R09-06).
  const smartpanel_ui::TouchStateMachine::Output out = s_touch_sm.abandon();
  if (out.send_release && out.button_nr > 0)
  {
    LOGI(kTag, "button released (view closed): button %u", out.button_nr);
    post_button(out.button_nr, false);
  }
  // The objects go with lv_obj_clean() of the view; every use checks for nullptr, a failure meanwhile is not shown
  // later.
  s_err_frame = nullptr;
  s_err_shown = false;
  s_bg_img = nullptr;
  s_bg_dsc.data = nullptr;
  s_oled_frame = nullptr;
  s_oled_img = nullptr;
  for (lv_obj_t *&led : s_led_objs)
  {
    led = nullptr;
  }
  for (lv_obj_t *&band : s_sep_bands)
  {
    band = nullptr;
  }
}

namespace
{

// Refresh step: copies a new SmartPanel snapshot from the source when its sequence changed; the no-CLU fields
// decided by this task stay with the CLU source (copy_smart_panel_snap, UI-5).  Used by the 1 s refresh and the fast
// tick.  Returns true when the snapshot was copied (the OLED must be redrawn). ui task only.
bool refresh_snapshot()
{
  const uint32_t snap_seq = source::snap_seq();
  bool snap_changed = (snap_seq != s_last_snap_seq);
  if (snap_changed && s_snap != nullptr)
  {
    if (source::copy_snap(*s_snap))
    {
      s_last_snap_seq = snap_seq;
    }
    else
    {
      snap_changed = false;
    }
  }
  // The module source is told the thermostat icon width this view draws (posted on a change, retried while refused).
  if (s_snap != nullptr)
  {
    source::report_icon_width(*s_snap, s_icon_table);
  }
  return snap_changed;
}

// Refresh step: updates the no-CLU sign, its blink phase and the FreeDraw timeout screen in the snapshot (CLU
// source; the module source sets them in the model).  Returns true when any of them changed. ui task only.
bool refresh_no_clu_state()
{
  return s_snap != nullptr && source::refresh_no_clu(*s_snap, millis());
}

// Refresh step: applies the separator layout and style of the skin, only when the skin changes (R2, Z-137).
// ui task only.
void refresh_separators(const settings::Settings &s, const smartpanel_skins::SkinSpec &skin)
{
  if (std::strcmp(s_last_sep_skin_id, s.smartpanel_skin) == 0)
  {
    return;
  }
  std::strncpy(s_last_sep_skin_id, s.smartpanel_skin, sizeof(s_last_sep_skin_id) - 1);
  s_last_sep_skin_id[sizeof(s_last_sep_skin_id) - 1] = '\0';

  if (s_sep_bands[0] != nullptr)
  {
    apply_separators(skin);
  }
}

} // namespace

// Refreshes the SmartPanel screen view: OLED framebuffer, LEDs, beep indicator, skin background.
void smartpanel_screen_refresh()
{
  const settings::Settings s = config_store::get();
  const smartpanel_skins::SkinSpec *skin = smartpanel_skins::skin_for_id(s.smartpanel_skin);
  s_skin = skin;

  // An uploaded assets image put into use: reload the skin and re-render the OLED with its fonts.
  const std::uint32_t assets_gen = assets::generation();
  const bool assets_changed = assets_gen != s_assets_generation;
  s_assets_generation = assets_gen;
  if (assets_changed)
  {
    LOGI(kTag, "assets image %u in use: reloading skin and OLED", static_cast<unsigned>(assets_gen));
    s_oled_render_pending = true;
  }

  // Refresh background.
  update_background(s, assets_changed);

  // Snapshot first, then the no-CLU state that is written into it.
  bool snap_changed = refresh_snapshot();
  if (refresh_no_clu_state())
  {
    snap_changed = true;
  }

  const int page_nr = (s_snap != nullptr) ? s_snap->panel.page_nr : 1;
  const int page_idx = (page_nr >= 1 && page_nr <= 4) ? (page_nr - 1) : 0;

  refresh_separators(s, *skin);

  // Refresh OLED and LEDs.
  update_oled(*skin, snap_changed);
  update_leds(*skin, page_idx);
}

// Posts the releases the queue refused (ui task, any view, R09-06).
void smartpanel_screen_flush_releases()
{
  flush_pending_releases();
}

// Fast tick called on every ui loop pass (5–30 ms) in SmartPanel mode.
// Re-renders the OLED when the snap sequence number of the source changed (new data from the grenton or tfbus task).
// Updates LED colours from FeedbackWindows; updates the beep frame; posts waiting button releases.
// Uses the skin cached by the 1 s refresh; config_store::get() stays in the refresh.
// Sets LVGL styles only when the value changes (caches per LED and frame already maintained).
void smartpanel_screen_tick()
{
  // A release the queue refused earlier goes out now (Z-155).
  flush_pending_releases();
  update_error_frame();
  if (s_snap == nullptr)
  {
    return;
  }

  // Re-render the OLED only when the snap sequence changed (A2: OLED changes from scripts appear
  // within one ui period instead of waiting up to kUiStatusRefreshMs).  The copy keeps the no-CLU fields (UI-5).
  const bool snap_changed = refresh_snapshot();

  // Skin from the last 1 s refresh (no settings copy at the ui loop rate).
  const smartpanel_skins::SkinSpec *skin = s_skin;
  if (skin == nullptr)
  {
    return;
  }

  const int page_nr = s_snap->panel.page_nr;
  const int page_idx = (page_nr >= 1 && page_nr <= 4) ? (page_nr - 1) : 0;

  update_oled(*skin, snap_changed);
  update_leds(*skin, page_idx);
}

} // namespace ui::smartpanel

namespace ui
{

// See ui/ui.h.
bool smartpanel_no_memory()
{
  return smartpanel::s_no_memory.load(std::memory_order_relaxed);
}

} // namespace ui
