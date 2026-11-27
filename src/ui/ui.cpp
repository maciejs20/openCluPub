// Screen interface: LVGL setup (PARTIAL render: two small buffers copied into the single RGB frame), the frame
// statistics (Z-200), the ui
// task loop (render, touch, screen off, OTA overlay), the pin of the shown frame for the web page's screen
// image, the replay of the web preview's touch gestures merged into the touch input, and the display stop before a
// restart or deep sleep (Z-581).
// Public API and threading rules: ui/ui.h.

#include "ui/ui.h"

#include <Arduino.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/semphr.h>
#include <lvgl.h>

#include <atomic>

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/bsp.h"
#include "bsp/display/display.h"
#include "bsp/gt911/gt911.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "settings_model.h"
#include "core/supervisor.h"
#include "power/power_manager.h"
#include "frame_stats.h"
#include "screen_capture.h"
#include "touch_replay.h"
#include "ui/lv_port_mem.h"
#include "ui/service/grenton_status.h"
#include "ui/service/main_screen.h"
#include "ui/service/ota_overlay.h"
#include "ui/smartpanel/background.h"
#include "log_repeat.h"
#include <cstring>

namespace ui
{

namespace
{

constexpr const char *kTag = "ui";
constexpr int kOtaIdle = -1;

using screen_capture::PinState;
using screen_capture::PinStep;
using screen_capture::DisplayStopStep;

TaskHandle_t s_task = nullptr;
std::atomic<bool> s_running{false};
std::atomic<bool> s_active{true};
std::atomic<int> s_ota_percent{kOtaIdle};
std::atomic<int> s_ota_result{0};   // 0 = none, 1 = success, -1 = failure
std::atomic<bool> s_screen_dirty{false}; // set by the config listener, cleared by the ui task

lv_display_t *s_display = nullptr;
bool s_swallow_touch = false; // the waking touch is ignored until the finger is lifted

// Frame statistics (Z-200): the meter is written by the ui task only (LVGL event and flush callbacks);
// a copy is published under s_stats_mu once per frame and read by the httpd task (/api/status).
frame_stats::Meter s_meter(static_cast<uint16_t>(board::kLcdWidth), static_cast<uint16_t>(board::kLcdHeight));
SemaphoreHandle_t s_stats_mu = nullptr;
StaticSemaphore_t s_stats_mu_buf;
frame_stats::Stats s_stats_pub;

// Screen image (ui.h).  All in internal RAM: the httpd task changes s_pin with compare-exchange,
// which does not work on PSRAM on Xtensa.  s_front and s_frame_seq are written by the ui task in
// flush_partial_cb; s_pin_fb and s_pin_seq by the ui task before it publishes PinState::Pinned.
std::atomic<uint8_t> s_pin{static_cast<uint8_t>(PinState::Idle)};
std::atomic<const void *> s_front{nullptr};
std::atomic<uint32_t> s_frame_seq{0};
std::atomic<const void *> s_pin_fb{nullptr};
std::atomic<uint32_t> s_pin_seq{0};
// Secret Key area of the pinned frame (Z-916): x, y, w, h packed 16 bits each, 0 = none; the ui task writes it before
// it publishes PinState::Pinned and widens it on every pass while the pin lasts (the line may appear or move between
// two slices), the httpd task reads it for every slice (capture_cover()).
std::atomic<uint64_t> s_pin_cover{0};
uint32_t s_hold_since_ms = 0; // ui task only: start of the current run of held renders
bool s_holding = false;        // ui task only: the last loop held its render
// Pin per slice (0.2.8): a Dekker handshake of two flags in internal RAM.  The ui task sets
// s_ui_rendering before it decides to render and checks s_slice_open; the httpd task sets s_slice_open before
// it reads a slice and checks s_ui_rendering.  With seq_cst stores and loads at most one of them goes on, so a
// slice is never read while LVGL copies an area into the single panel frame.
std::atomic<bool> s_ui_rendering{false};
std::atomic<bool> s_slice_open{false};

// Display stop for a restart or deep sleep (Z-581): s_stop_req is set by the restarting task (shutdown handler) or
// the app loop (deep sleep) and read by the ui task; s_display_stopped is set by the ui task after the panel driver
// stopped and read by the waiting task.  s_stop_ran: ui task only, the stop was attempted (LVGL stays off after it).
std::atomic<bool> s_stop_req{false};
std::atomic<bool> s_display_stopped{false};
bool s_stop_ran = false;

// Single slot of the web preview's touch trace (ui.h).  Idle -> Writing by the httpd task
// (compare-exchange, so in internal RAM), Writing -> Ready or back to Idle by the same task; Ready ->
// Playing and Playing -> Idle by the ui task.  The buffer and the count are written only in Writing and
// read by the ui task only from Ready until it sets Idle, so the slot state alone hands them over.
enum class TraceSlot : uint8_t
{
  Idle,
  Writing,
  Ready,
  Playing,
};
std::atomic<uint8_t> s_trace_slot{static_cast<uint8_t>(TraceSlot::Idle)};
std::atomic<touch_replay::Point *> s_trace_buf{nullptr}; // PSRAM, allocated on the first claim and kept
std::atomic<uint16_t> s_trace_count{0};
touch_replay::Replay s_replay; // ui task only

// Config listener: marks the ui settings copy stale after every save and sets s_screen_dirty when screen_mode or
// smartpanel_skin change.  Called from the task that wrote the settings (httpd); only sets flags.
void on_config_changed(uint32_t changed)
{
  if (changed != 0)
  {
    service::settings_changed();
  }
  if ((changed & config_store::kChangedScreen) != 0)
  {
    s_screen_dirty.store(true);
  }
}

// LVGL tick source: milliseconds since boot.
uint32_t tick_cb()
{
  return millis();
}

// Log tag of the forwarded LVGL lines.
constexpr const char *kLvglTag = "lvgl";
// Repeat filter of the LVGL lines (Z-933): a warning raised from a draw or layout path repeats every frame.  Written
// and read only by log_cb in the ui task (LVGL runs only there); about 100 B.
log_repeat::Filter s_lvgl_repeats;

// LVGL log output (warnings and errors only, see lv_conf.h) into the project log; a line equal to the previous one
// is counted instead of logged, and the count is logged before the next different line.  ui task only.
void log_cb(lv_log_level_t level, const char *buf)
{
  const log_repeat::Verdict v = s_lvgl_repeats.feed(buf);
  if (!v.log)
  {
    return;
  }
  if (v.skipped > 0)
  {
    LOGW(kLvglTag, "previous line repeated %lu times", static_cast<unsigned long>(v.skipped));
  }
  if (level >= LV_LOG_LEVEL_ERROR)
  {
    LOGE(kLvglTag, "%s", buf);
  }
  else
  {
    LOGW(kLvglTag, "%s", buf);
  }
}

// Microsecond clock of the frame statistics (wraps every ~71 min; the meter subtracts modulo 2^32).
uint32_t now_us()
{
  return static_cast<uint32_t>(esp_timer_get_time());
}

// Copies the meter's statistics for other tasks (ui task, once per frame).  A busy lock skips this copy;
// the next frame publishes again.
void publish_frame_stats()
{
  const rtos::MutexLock lock(s_stats_mu, pdMS_TO_TICKS(cfg::kUiFrameStatsLockWaitMs));
  if (lock.locked())
  {
    s_stats_pub = s_meter.stats();
  }
}

// LVGL refresh start (LV_EVENT_REFR_START, ui task inside lv_timer_handler()): opens a frame of the
// statistics.  A refresh with nothing to draw never reaches the last flush; the next start drops it.
void refr_start_cb(lv_event_t *)
{
  s_meter.begin(now_us());
}

// PARTIAL render (0.2.5): LVGL renders the invalidated areas in chunks of cfg::kUiPartialBufLines lines into
// two small PSRAM buffers and calls this for every chunk; the chunk is copied into the single shown panel frame
// at once, without waiting for the vsync (the panel may show a half-updated area for one frame - by design of
// this render mode).  The last chunk ends the statistics frame (render time includes the copies; no switch, so
// switch_late stays 0) and moves the frame counter of the web page's screen image; the shown frame is always
// the same.  Runs in the ui task inside lv_timer_handler().
void flush_partial_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px)
{
  frame_stats::Area a;
  a.x1 = area->x1;
  a.y1 = area->y1;
  a.x2 = area->x2;
  a.y2 = area->y2;
  s_meter.add_area(a);
  supervisor::mark(supervisor::Task::Ui, supervisor::Stage::UiFlush);
  // A refused copy is logged by the driver on change; the area stays as it was until its next redraw.
  display::draw(area->x1, area->y1, area->x2, area->y2, px);
  supervisor::mark(supervisor::Task::Ui, supervisor::Stage::UiRender);
  if (lv_display_flush_is_last(disp))
  {
    s_meter.end(now_us());
    publish_frame_stats();
    s_front.store(display::frame_buffer(0));
    s_frame_seq.fetch_add(1);
  }
  // The pixels are already in the panel frame: the buffer is free at once.
  lv_display_flush_ready(disp);
}

// Converts touch coordinates when the GT911 configuration uses another resolution than the LCD.
void scale_point(const gt911::Point &p, int32_t &x, int32_t &y)
{
  const gt911::Info &info = gt911::info();
  x = p.x;
  y = p.y;
  if (info.x_max != 0 && info.x_max != display::width())
  {
    x = static_cast<int32_t>(p.x) * static_cast<int32_t>(display::width()) / info.x_max;
  }
  if (info.y_max != 0 && info.y_max != display::height())
  {
    y = static_cast<int32_t>(p.y) * static_cast<int32_t>(display::height()) / info.y_max;
  }
  x = LV_CLAMP(0, x, static_cast<int32_t>(display::width()) - 1);
  y = LV_CLAMP(0, y, static_cast<int32_t>(display::height()) - 1);
}

// Starts the replay of a trace the httpd task published (ui task).
void start_pending_trace()
{
  if (static_cast<TraceSlot>(s_trace_slot.load()) != TraceSlot::Ready)
  {
    return;
  }
  const touch_replay::Point *points = s_trace_buf.load();
  const uint16_t count = s_trace_count.load();
  s_replay.start(points, count);
  s_trace_slot.store(static_cast<uint8_t>(TraceSlot::Playing));
  LOGI(kTag, "web touch replay: %u points, %u ms", static_cast<unsigned>(count),
       static_cast<unsigned>(points[count - 1].t));
}

// Filter of the real GT911 reads (ui task only): keeps the state over a failed read and backs off on a stuck bus.
touch_replay::TouchFilter s_touch_filter({cfg::kTouchFailReleaseReads, cfg::kTouchBackoffAfter, cfg::kTouchBackoffMs});

// Maps the GT911 read outcome to the pure filter's outcome.
touch_replay::ReadOutcome to_outcome(gt911::ReadResult r)
{
  switch (r)
  {
  case gt911::ReadResult::Frame:
    return touch_replay::ReadOutcome::Frame;
  case gt911::ReadResult::NotReady:
    return touch_replay::ReadOutcome::NotReady;
  case gt911::ReadResult::Error:
    break;
  }
  return touch_replay::ReadOutcome::Error;
}

// One read of the real touch controller through s_touch_filter (ui task); no controller = no finger, a valid "lifted"
// reading.  A change of the back-off state is logged once and reported to bsp::status() (health check "touch").
touch_replay::Input read_real_touch()
{
  touch_replay::Input real;
  real.ok = true;
  if (!gt911::ready())
  {
    return real;
  }
  const uint32_t now = millis();
  if (!s_touch_filter.poll_due(now))
  {
    return s_touch_filter.state();
  }
  const bool was_failed = s_touch_filter.failed();
  gt911::Point pts[1];
  uint8_t count = 0;
  const gt911::ReadResult r = gt911::read(pts, 1, count);
  int32_t x = 0;
  int32_t y = 0;
  if (count > 0)
  {
    scale_point(pts[0], x, y);
  }
  real = s_touch_filter.update(to_outcome(r), count > 0, static_cast<uint16_t>(x), static_cast<uint16_t>(y), now);
  const bool failed = s_touch_filter.failed();
  if (failed != was_failed)
  {
    if (failed)
    {
      LOGW(kTag, "touch controller does not answer - polled once per %u ms",
           static_cast<unsigned>(cfg::kTouchBackoffMs));
    }
    else
    {
      LOGI(kTag, "touch controller answers again");
    }
    bsp::report_touch_failed(failed);
  }
  return real;
}

// One pointer reading (ui task): starts a published trace, reads the real touch controller and merges both - a real
// finger wins and aborts the replay.  The slot is free again once the replay reported its release or was aborted.
touch_replay::Merged read_pointer()
{
  start_pending_trace();
  const touch_replay::Input real = read_real_touch();
  const touch_replay::Merged m = touch_replay::merge(real, s_replay, millis());
  if (m.aborted)
  {
    LOGI(kTag, "web touch replay aborted by a real touch");
  }
  if (m.aborted || m.finished)
  {
    s_trace_slot.store(static_cast<uint8_t>(TraceSlot::Idle));
  }
  return m;
}

// LVGL pointer read callback (ui task): one pointer reading (real touch or web replay); a touch counts
// as user activity.  The touch that woke the screen is reported as released until the finger is lifted.
void touch_read_cb(lv_indev_t *, lv_indev_data_t *data)
{
  static int32_t last_x = 0;
  static int32_t last_y = 0;
  supervisor::mark(supervisor::Task::Ui, supervisor::Stage::UiTouch);
  const touch_replay::Merged m = read_pointer();
  supervisor::mark(supervisor::Task::Ui, supervisor::Stage::UiRender);
  if (m.ok && m.down)
  {
    power_manager::note_activity();
    if (!s_swallow_touch)
    {
      last_x = m.x;
      last_y = m.y;
      data->point.x = last_x;
      data->point.y = last_y;
      data->state = LV_INDEV_STATE_PRESSED;
      return;
    }
  }
  else if (m.ok)
  {
    // A real release (a new frame without a finger, or the replay's release): the next touches work normally.  A
    // release forced by failed reads (m.ok false) keeps the swallow.
    s_swallow_touch = false;
  }
  data->point.x = last_x;
  data->point.y = last_y;
  data->state = LV_INDEV_STATE_RELEASED;
}

// The render mode, in one place (Z-200): two PSRAM draw buffers of kUiPartialBufLines lines, flush_partial_cb
// copies them into the single panel frame.  Called from lvgl_init(); false = no frame buffer or no memory for the
// draw buffers.
bool setup_render_mode()
{
  if (display::frame_buffer(0) == nullptr)
  {
    LOGE(kTag, "no frame buffer from display driver");
    return false;
  }
  const size_t bytes = static_cast<size_t>(display::width()) * cfg::kUiPartialBufLines * sizeof(uint16_t);
  // Allocated once for the whole run and listed on the memory page.
  void *buf1 = psram::allocate(bytes, "lvgl draw buffer 1", kTag);
  void *buf2 = psram::allocate(bytes, "lvgl draw buffer 2", kTag);
  if (buf1 == nullptr || buf2 == nullptr)
  {
    LOGE(kTag, "no memory for LVGL draw buffers (2 x %u B)", static_cast<unsigned>(bytes));
    psram::release(buf1);
    psram::release(buf2);
    return false;
  }
  lv_display_set_buffers(s_display, buf1, buf2, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(s_display, flush_partial_cb);
  return true;
}

// Reserves the LVGL pool, creates the LVGL display in the configured render variant and the touch input.  Called
// from start() before the ui task exists.  false = no pool, no display object or no frame buffers.  The pointer input
// exists also without a touch controller: the web preview's touch replay uses it.
bool lvgl_init()
{
  // The LVGL pool must exist before lv_init() hands it to the TLSF allocator.
  if (!lvgl_pool_reserve())
  {
    return false;
  }
  lv_init();
  lv_tick_set_cb(tick_cb);
  lv_log_register_print_cb(log_cb);

  s_display = lv_display_create(static_cast<int32_t>(display::width()), static_cast<int32_t>(display::height()));
  if (s_display == nullptr)
  {
    return false;
  }
  lv_display_set_color_format(s_display, LV_COLOR_FORMAT_RGB565);
  if (!setup_render_mode())
  {
    return false;
  }
  // Frame statistics hook, independent of the render mode (Z-200).
  lv_display_add_event_cb(s_display, refr_start_cb, LV_EVENT_REFR_START, nullptr);

  lv_indev_t *indev = lv_indev_create();
  if (indev == nullptr)
  {
    LOGE(kTag, "no LVGL pointer input - UI is view-only");
    return true;
  }
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, touch_read_cb);
  lv_indev_set_display(indev, s_display);
  if (!gt911::ready())
  {
    LOGW(kTag, "touch not available - only the web preview touches the UI");
  }
  return true;
}

// Screen off: only touch polling, real or web replay (a touch wakes the panel and is swallowed until
// it ends).
void poll_touch_while_off()
{
  const touch_replay::Merged m = read_pointer();
  if (m.ok && m.down)
  {
    s_swallow_touch = true;
    power_manager::note_activity();
  }
}

// Applies the OTA progress and result reported by the httpd task to the overlay (ui task).
void handle_ota_events()
{
  const int pct = s_ota_percent.exchange(kOtaIdle);
  if (pct != kOtaIdle)
  {
    service::ota_overlay_update(pct);
  }
  const int result = s_ota_result.exchange(0);
  if (result != 0)
  {
    service::ota_overlay_finish(result > 0);
  }
}

// Packs an area for s_pin_cover: x, y, w, h 16 bits each.
uint64_t pack_cover(const screen_capture::Rect &r)
{
  return (static_cast<uint64_t>(r.x) << 48) | (static_cast<uint64_t>(r.y) << 32) | (static_cast<uint64_t>(r.w) << 16) |
         r.h;
}

// Unpacks an area of s_pin_cover.
screen_capture::Rect unpack_cover(uint64_t v)
{
  return screen_capture::Rect{static_cast<uint16_t>(v >> 48), static_cast<uint16_t>(v >> 32),
                              static_cast<uint16_t>(v >> 16), static_cast<uint16_t>(v)};
}

// Secret Key area on the screen now, packed for s_pin_cover (0 without the CLU emulation or while hidden).  ui task.
uint64_t secret_cover()
{
  uint16_t x = 0;
  uint16_t y = 0;
  uint16_t w = 0;
  uint16_t h = 0;
  if constexpr (board::kFeatures.clu)
  {
    if (!service::grenton_status_secret_area(x, y, w, h))
    {
      return 0;
    }
  }
  return pack_cover(screen_capture::Rect{x, y, w, h});
}

// Screen image, ui side (ui task, between two lv_timer_handler() calls, so the shown frame is
// complete).  Pins the shown frame when the httpd task asks for it.  Returns true when the next
// render must be skipped: the httpd task is reading a slice of the single frame (0.2.8), only until the hold
// limit passes.  Leaves
// s_ui_rendering set when the render may go on; render_done() clears it.
bool service_capture()
{
  // Announces the render before the pin and slice checks (Dekker handshake with capture_slice_begin()).
  s_ui_rendering.store(true);
  const auto state = static_cast<PinState>(s_pin.load());
  if (state == PinState::Requested)
  {
    const void *front = s_front.load();
    if (front == nullptr)
    {
      s_pin.store(static_cast<uint8_t>(PinState::NoFrame));
      return false;
    }
    s_pin_fb.store(front);
    s_pin_seq.store(s_frame_seq.load());
    s_pin_cover.store(secret_cover());
    s_holding = false;
    // Publishes the pin after the frame pointer and number (seq_cst store orders them).
    s_pin.store(static_cast<uint8_t>(PinState::Pinned));
    return false;
  }
  if (state != PinState::Pinned)
  {
    s_holding = false;
    return false;
  }
  // The ui keeps rendering between slices: the cover grows to hold the Secret Key line wherever it is now, so a slice
  // read after the line appeared or moved is covered too.  Only this task writes s_pin_cover.
  const uint64_t old_cover = s_pin_cover.load();
  const uint64_t new_cover =
      pack_cover(screen_capture::rect_union(unpack_cover(old_cover), unpack_cover(secret_cover())));
  if (new_cover != old_cover)
  {
    s_pin_cover.store(new_cover);
  }
  // Every refresh copies into the single shown frame, so a render waits only while a slice is read.
  const uint32_t now = millis();
  const PinStep step = screen_capture::pin_step(s_slice_open.load(), s_holding ? now - s_hold_since_ms : 0,
                                                cfg::kUiFrameHoldMaxMs);
  if (step == PinStep::Hold)
  {
    if (!s_holding)
    {
      s_holding = true;
      s_hold_since_ms = now;
    }
    s_ui_rendering.store(false);
    return true;
  }
  s_holding = false;
  if (step == PinStep::Revoke)
  {
    uint8_t expected = static_cast<uint8_t>(PinState::Pinned);
    if (s_pin.compare_exchange_strong(expected, static_cast<uint8_t>(PinState::Revoked)))
    {
      // Seqlock write side: the revoke must be visible before the first pixel drawn into the frame.
      std::atomic_thread_fence(std::memory_order_seq_cst);
      LOGW(kTag, "screen image packing took longer than %lu ms - frame taken back",
           static_cast<unsigned long>(cfg::kUiFrameHoldMaxMs));
    }
  }
  return false;
}

// Ui task, after a render or a skipped one: the frame is no longer being written, a slice may open.
void render_done()
{
  s_ui_rendering.store(false);
}

// Ui task: stops the panel for good (Z-581).  A pinned frame of the web page is taken back (its copy then fails the
// capture_intact() check), no frame is published any more, s_ui_rendering stays set so no slice opens on the freed
// frame, and the driver is deleted.
void stop_panel()
{
  uint8_t pinned = static_cast<uint8_t>(PinState::Pinned);
  s_pin.compare_exchange_strong(pinned, static_cast<uint8_t>(PinState::Revoked));
  s_front.store(nullptr);
  s_stop_ran = true;
  if (display::shutdown())
  {
    s_display_stopped.store(true);
  }
}

// Ui task, at the top of a pass: handles a display stop request.  Run = no request, the pass goes on; otherwise the
// pass ends after this call (Wait: a slice of the frame is read, try next pass; Stop/Stopped: no LVGL any more).
// The render side of the slice handshake is announced before the slice is checked (as in service_capture()).
DisplayStopStep service_display_stop()
{
  const bool requested = s_stop_req.load();
  if (!requested && !s_stop_ran)
  {
    return DisplayStopStep::Run;
  }
  s_ui_rendering.store(true);
  const DisplayStopStep step = screen_capture::display_stop_step(requested, s_stop_ran, s_slice_open.load());
  if (step == DisplayStopStep::Wait)
  {
    s_ui_rendering.store(false);
  }
  else if (step == DisplayStopStep::Stop)
  {
    stop_panel();
  }
  return step;
}

// esp_restart() shutdown handler (registered in start(), so it runs before the supervisor's last handler): stops the
// panel through the ui task and, when that worked, marks the restart breadcrumb.  Runs on the restarting task with
// the scheduler running; nothing is logged (the log is flushed before esp_restart()).
void stop_display_on_restart()
{
  if (stop_display(cfg::kRestartDisplayStopMs))
  {
    supervisor::note_display_stopped();
  }
}

// Body of the ui task: watchdog, display stop before a restart, screen on/off switch, the frame pin of the web page,
// periodic refresh of the main screen and LVGL timers.  Waits between loops for the time LVGL asks for,
// clamped to cfg::kUiPeriodMinMs..kUiPeriodMaxMs.
void task(void *)
{
  supervisor::register_task(supervisor::Task::Ui);
  bool was_active = !s_active.load();
  uint32_t last_refresh = 0;
  uint32_t last_pool_check = 0;
  for (;;)
  {
    supervisor::feed(supervisor::Task::Ui);
    // Display stop (Z-581) first: after it no LVGL call runs, so nothing flushes into the freed frame.
    const DisplayStopStep stop = service_display_stop();
    if (stop != DisplayStopStep::Run)
    {
      supervisor::mark(supervisor::Task::Ui, supervisor::Stage::Idle);
      vTaskDelay(pdMS_TO_TICKS(stop == DisplayStopStep::Wait ? cfg::kUiPeriodMinMs : cfg::kUiScreenOffPollMs));
      continue;
    }
    // LVGL pool check on its own clock: it runs also while the screen is off or a frame is held, and between
    // LVGL calls, never inside an allocation.
    if (millis() - last_pool_check >= cfg::kUiStatusRefreshMs)
    {
      last_pool_check = millis();
      lvgl_pool_service();
    }
    const bool hold = service_capture();
    const bool active = s_active.load();
    if (active != was_active)
    {
      was_active = active;
      if (active)
      {
        // Data may have changed while the screen was off - full redraw.  Kept in 0.2.5 (Z-200): the web page's
        // wake (api_screen.cpp wake_screen()) waits for a new frame after the wake, and only a redraw makes one.
        service::main_refresh();
        lv_obj_invalidate(lv_screen_active());
        last_refresh = millis();
      }
    }
    if (!active)
    {
      supervisor::mark(supervisor::Task::Ui, supervisor::Stage::UiTouch);
      render_done();
      poll_touch_while_off();
      supervisor::mark(supervisor::Task::Ui, supervisor::Stage::Idle);
      vTaskDelay(pdMS_TO_TICKS(cfg::kUiScreenOffPollMs));
      continue;
    }
    if (hold)
    {
      // The web page copies the frame LVGL would draw into next: no render (and no touch input)
      // until the copy ends or the hold limit passes.
      supervisor::mark(supervisor::Task::Ui, supervisor::Stage::UiFrameHold);
      vTaskDelay(pdMS_TO_TICKS(cfg::kUiPeriodMinMs));
      continue;
    }

    supervisor::mark(supervisor::Task::Ui, supervisor::Stage::UiRender);
    handle_ota_events();
    const uint32_t now = millis();
    // Immediate refresh when screen settings change (screen_mode, smartpanel_skin).
    if (s_screen_dirty.exchange(false))
    {
      last_refresh = now;
      service::main_refresh();
      lv_obj_invalidate(lv_screen_active());
    }
    else if (now - last_refresh >= cfg::kUiStatusRefreshMs)
    {
      last_refresh = now;
      service::main_refresh();
      service::ota_overlay_tick();
    }
    // Fast tick: updates press feedback (LEDs, beep frame) and OLED when snap changed.
    // Runs on every loop pass before lv_timer_handler() so 150 ms effects fire within one period.
    service::main_tick();
    uint32_t wait = lv_timer_handler();
    render_done();
    supervisor::mark(supervisor::Task::Ui, supervisor::Stage::Idle);
    wait = LV_CLAMP(cfg::kUiPeriodMinMs, wait, cfg::kUiPeriodMaxMs);
    vTaskDelay(pdMS_TO_TICKS(wait));
  }
}

} // namespace

// Starts LVGL, the screens and the ui task (setup, once).  false = no display or LVGL error.
bool start()
{
  if (s_task != nullptr)
  {
    return true;
  }
  if (!display::ready())
  {
    LOGW(kTag, "display not ready - UI not started");
    return false;
  }
  s_stats_mu = xSemaphoreCreateMutexStatic(&s_stats_mu_buf);
  if (!lvgl_init())
  {
    LOGE(kTag, "LVGL init failed");
    return false;
  }
  if constexpr (board::kFeatures.smartpanel)
  {
    smartpanel::init();
  }
  service::main_create();
  service::ota_overlay_create();
  config_store::add_listener(on_config_changed);

  const cfg::TaskSpec &spec = cfg::kTaskUi;
  if (xTaskCreatePinnedToCore(task, spec.name, spec.stack_bytes, nullptr, spec.priority, &s_task, spec.core) != pdPASS)
  {
    s_task = nullptr;
    LOGE(kTag, "task create failed");
    return false;
  }
  s_running.store(true);
  // Registered after the supervisor's breadcrumb handler, so esp_restart() (newest first) runs it before that one.  The
  // Wi-Fi stop handler is registered later by the net task (esp_wifi_init), so it usually runs before this one.
  const esp_err_t shut = esp_register_shutdown_handler(&stop_display_on_restart);
  if (shut != ESP_OK)
  {
    LOGE(kTag, "display stop handler not registered: %s", esp_err_to_name(shut));
  }
  LOGI(kTag, "started (LVGL %d.%d.%d)", LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);
  return true;
}

// true once the ui task runs (any task).
bool running()
{
  return s_running.load();
}

// Stops the panel before a restart or deep sleep and waits up to `wait_ms` in one-tick steps; true when stopped.
// Without the ui task the caller stops it itself (no other task draws then); on the ui task itself (restart asked
// from a screen) the step runs at once.
bool stop_display(uint32_t wait_ms)
{
  if (s_task == nullptr)
  {
    return display::shutdown();
  }
  s_stop_req.store(true);
  if (xTaskGetCurrentTaskHandle() == s_task)
  {
    service_display_stop();
    return s_display_stopped.load();
  }
  const TickType_t start = xTaskGetTickCount();
  while (!s_display_stopped.load() && xTaskGetTickCount() - start < pdMS_TO_TICKS(wait_ms))
  {
    vTaskDelay(1);
  }
  return s_display_stopped.load();
}

// Switches rendering on or off (any task; the ui task applies it in its next loop).
void set_active(bool on)
{
  s_active.store(on);
}

// Screen on or off as last set by the power manager (any task).
bool active()
{
  return s_active.load();
}

// Reports OTA progress for the overlay (any task).
void ota_progress(int percent)
{
  s_ota_percent.store(LV_CLAMP(0, percent, 100));
}

// Reports the OTA result for the overlay (any task).
void ota_finished(bool ok)
{
  s_ota_result.store(ok ? 1 : -1);
}

// Display state from the build, the driver and the ui task (any task).
screen_capture::DisplayState display_state()
{
  return screen_capture::display_state(board::kFeatures.display, bsp::status().display, s_running.load());
}

// Frames shown since the start (any task).
uint32_t frame_seq()
{
  return s_frame_seq.load();
}

// Copy of the frame statistics (any task); false when the ui task does not run or the lock stayed busy.
bool render_stats(frame_stats::Stats &out)
{
  if (!s_running.load())
  {
    return false;
  }
  const rtos::MutexLock lock(s_stats_mu, pdMS_TO_TICKS(cfg::kUiFrameStatsLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  out = s_stats_pub;
  return true;
}

// See ui/ui.h.
uint32_t switch_late()
{
  frame_stats::Stats fs;
  return render_stats(fs) ? fs.switch_late : 0;
}

// httpd task: copies the current Secret Key cover of the pin (widened by the ui task while the pin lasts) into the
// cover fields of `out`.
void capture_cover(Frame &out)
{
  const screen_capture::Rect r = unpack_cover(s_pin_cover.load());
  out.cover_x = r.x;
  out.cover_y = r.y;
  out.cover_w = r.w;
  out.cover_h = r.h;
}

// httpd task: claims the single transfer (Idle -> Requested) and polls until the ui task pins the
// frame or `wait_ms` passes.  Polling, not a semaphore: the ui loop already wakes every few ms and
// the wait happens once per image.
Capture capture_begin(Frame &out, uint32_t wait_ms)
{
  if (!s_running.load())
  {
    return Capture::NoFrame;
  }
  uint8_t expected = static_cast<uint8_t>(PinState::Idle);
  if (!s_pin.compare_exchange_strong(expected, static_cast<uint8_t>(PinState::Requested)))
  {
    return Capture::Busy;
  }
  const uint32_t start = millis();
  for (;;)
  {
    const auto state = static_cast<PinState>(s_pin.load());
    if (state == PinState::Pinned)
    {
      out.pixels = static_cast<const uint8_t *>(s_pin_fb.load());
      out.bytes = display::frame_buffer_bytes();
      out.width = static_cast<uint16_t>(display::width());
      out.height = static_cast<uint16_t>(display::height());
      out.seq = s_pin_seq.load();
      capture_cover(out);
      return Capture::Ok;
    }
    if (state == PinState::NoFrame)
    {
      s_pin.store(static_cast<uint8_t>(PinState::Idle));
      return Capture::NoFrame;
    }
    if (millis() - start >= wait_ms)
    {
      // Withdraws the request; when the ui task pinned the frame in the meantime, use it.
      expected = static_cast<uint8_t>(PinState::Requested);
      if (s_pin.compare_exchange_strong(expected, static_cast<uint8_t>(PinState::Idle)))
      {
        return Capture::Timeout;
      }
      continue;
    }
    vTaskDelay(pdMS_TO_TICKS(cfg::kUiPeriodMinMs));
  }
}

// httpd task, after copying a part of the frame: the copy is valid only if the pin still holds now
// (seqlock read side; the fence keeps the copy's reads before the state read).
bool capture_intact()
{
  std::atomic_thread_fence(std::memory_order_seq_cst);
  return static_cast<PinState>(s_pin.load()) == PinState::Pinned;
}

// httpd task, before reading one slice of the pinned frame: true when the slice may be read now.  Opens the slice
// unless the ui task is rendering into the frame (Dekker handshake with service_capture()); a refused attempt
// leaves nothing open.
bool capture_slice_begin()
{
  s_slice_open.store(true);
  if (s_ui_rendering.load())
  {
    s_slice_open.store(false);
    return false;
  }
  return true;
}

// httpd task, after reading the slice of capture_slice_begin(): the ui task may render again.
void capture_slice_end()
{
  s_slice_open.store(false);
}

// httpd task: ends the transfer of capture_begin(); the ui task renders freely again.
void capture_end()
{
  s_slice_open.store(false);
  s_pin.store(static_cast<uint8_t>(PinState::Idle));
}

// Claims the trace slot (Idle -> Writing) and hands out its buffer, allocated on the first claim (any
// task; the httpd task in practice).  Only the claimer allocates, so two claims never race on the buffer.
TouchSlot touch_claim(touch_replay::Point *&points, uint16_t &cap)
{
  points = nullptr;
  cap = 0;
  if (!s_running.load())
  {
    return TouchSlot::NoScreen;
  }
  uint8_t expected = static_cast<uint8_t>(TraceSlot::Idle);
  if (!s_trace_slot.compare_exchange_strong(expected, static_cast<uint8_t>(TraceSlot::Writing)))
  {
    return TouchSlot::Busy;
  }
  touch_replay::Point *buf = s_trace_buf.load();
  if (buf == nullptr)
  {
    buf = static_cast<touch_replay::Point *>(
        psram::allocate(sizeof(touch_replay::Point) * cfg::kScreenTouchMaxPoints, "web touch trace", kTag));
    if (buf == nullptr)
    {
      LOGE(kTag, "no memory for the web touch trace");
      s_trace_slot.store(static_cast<uint8_t>(TraceSlot::Idle));
      return TouchSlot::NoMemory;
    }
    s_trace_buf.store(buf);
  }
  points = buf;
  cap = cfg::kScreenTouchMaxPoints;
  return TouchSlot::Ok;
}

// Publishes the claimed trace (Writing -> Ready); the count is stored before the state, so the ui task
// reads it only after the trace is complete.  Without a claim it does nothing.
void touch_commit(uint16_t count)
{
  if (static_cast<TraceSlot>(s_trace_slot.load()) != TraceSlot::Writing || count == 0)
  {
    touch_cancel();
    return;
  }
  s_trace_count.store(count);
  s_trace_slot.store(static_cast<uint8_t>(TraceSlot::Ready));
}

// Gives the claimed slot back (Writing -> Idle); a slot in another state is left alone.
void touch_cancel()
{
  uint8_t expected = static_cast<uint8_t>(TraceSlot::Writing);
  s_trace_slot.compare_exchange_strong(expected, static_cast<uint8_t>(TraceSlot::Idle));
}

// Executes asynchronous SmartPanel background tasks (allocations, frees, decoding).
void background_step()
{
  if constexpr (board::kFeatures.smartpanel)
  {
    smartpanel::step();
  }
}

// Load state of the skin background, copied from the loader.
BackgroundStatus background_status()
{
  BackgroundStatus out;
  // Without the SmartPanel feature no skin is loaded: the default (empty, not ready) status.
  if constexpr (!board::kFeatures.smartpanel)
  {
    return out;
  }
  const smartpanel::Status st = smartpanel::status();
  std::memcpy(out.skin, st.skin, sizeof(out.skin));
  out.skin[sizeof(out.skin) - 1] = '\0';
  out.ready = st.ready;
  out.failed = st.failed;
  out.attempts = st.attempts;
  out.error = st.error;
  return out;
}

} // namespace ui
