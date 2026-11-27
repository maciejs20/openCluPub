#pragma once

// Screen interface (LVGL 9): the "ui" task on core 1.
//
// Rule: LVGL is called ONLY from the ui task.  Other modules never touch LVGL objects - they report
// events with the functions below (safe from any task, atomics only), and the ui task reads the
// state snapshots (net::status(), power_manager::status() ...) at its own pace.
//
// Screen off (set_active(false)): LVGL does not render, the task only polls touch; the first touch
// wakes the panel and does not reach the buttons.
//
// Screen image for the web page (GET /api/screen, docs/architektura.md): the httpd task asks for
// the frame now shown with capture_begin(); the ui task pins it between two renders.  The httpd task reads
// the frame in paced slices (0.2.8): capture_slice_begin() before and capture_slice_end() after each slice.
// The single panel frame is protected only while a slice is read - the ui renders between slices, so an image
// may combine two consecutive screen states, but no slice is torn.  A render is held for at most
// cfg::kUiFrameHoldMaxMs in a row, then the ui revokes the pin.  The httpd task checks capture_intact() after each
// slice; capture_end() releases the pin before the snapshot is sent.  One transfer at a time.

// Touch gesture of the web preview (POST /api/screen/touch, lib/ui/touch_replay): the httpd task claims the
// single trace slot with touch_claim(), writes the checked trace into the module's buffer and publishes it
// with touch_commit() (or gives the slot back with touch_cancel()).  The ui task replays it as touch input
// with the same timing through the same LVGL pointer and the same wake path as the real touch controller;
// a real touch aborts the replay.  The slot stays busy until the replay ends.
//
// Threads: start() from setup; the rest from any task (atomics, no locks, no logging in ISR).

#include <cstddef>
#include <cstdint>

#include "ui_display_state.h"

// Library types used only by reference here; their headers belong to libraries built only on a board with a
// display, so this header (included by always-built code, rule G4) only declares them.
namespace frame_stats
{
struct Stats;
}
namespace touch_replay
{
struct Point;
}

namespace ui
{

// Starts LVGL and the ui task.  false = display not available or LVGL error (the panel works
// without a screen).
bool start();
// true once the ui task runs.
bool running();

// Stops the RGB panel before a restart or deep sleep (Z-581): asks the ui task, which stops LVGL for good and
// deletes the panel driver (LCD DMA and bounce-buffer interrupt off) at the top of its next pass, and waits up to
// `wait_ms` in one-tick steps.  true: the panel is stopped.  Called by the ui shutdown handler (registered in start())
// and by the deep-sleep entry; without the ui task the panel is stopped by the caller.  Any task, no log.
bool stop_display(uint32_t wait_ms);

// Screen on (true) or off (false): the power manager switches the ui between rendering and polling.
void set_active(bool on);
// true while the screen is on (the ui task renders); false while it is off.
bool active();

// OTA progress (0..100) and its result - an overlay on the screen.
void ota_progress(int percent);
void ota_finished(bool ok);

// Display state for the web page: none (image without a screen), ok, failed.
ui_display_state::DisplayState display_state();
// Number of frames shown since the start; changes only when the ui task shows a new frame.
uint32_t frame_seq();
// Frame statistics since the start (render time, rendered area, full-frame renders, frame switches not
// confirmed in time; lib/ui/frame_stats, Z-200), copied under a lock with a timeout.  false = no screen (ui
// not running) or the lock stayed busy: `out` is unchanged, the caller leaves the values out.
bool render_stats(frame_stats::Stats &out);
// Frame switches not confirmed in time since the start (render_stats() switch_late), 0 when unknown.  Any task.
uint32_t switch_late();

// Figures of the LVGL own PSRAM pool (0.2.14, src/ui/lv_port_mem.cpp): bytes reserved, in use, peak use, largest
// free block, fragmentation %, chunks added and allowed, and whether the pool hit the chunk limit or a chunk
// allocation failed.  Updated by the ui task every cfg::kUiStatusRefreshMs.
struct LvglPool
{
  uint32_t total = 0;
  uint32_t used = 0;
  uint32_t peak = 0;
  uint32_t free_biggest = 0;
  uint8_t frag_pct = 0;
  uint8_t chunks = 0;
  uint8_t max_chunks = 0;
  bool at_limit = false;
  bool chunk_failed = false;
};
// Last published pool figures (atomic reads, any task); all zero before the ui starts.
LvglPool lvgl_pool();

// Result of capture_begin().
enum class Capture : uint8_t
{
  Ok,      // the frame is pinned: read it, then capture_end()
  Busy,    // another transfer is running
  NoFrame, // no screen (ui not running) or no frame shown yet
  Timeout, // the ui task did not pin the frame within the wait
};

// The pinned frame: RGB565 pixels in PSRAM, rows from the top without padding.
struct Frame
{
  const uint8_t *pixels = nullptr;
  size_t bytes = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  uint32_t seq = 0;
  // Area of the Secret Key line in this frame (Z-916), full-frame pixels; cover_w 0 = not on the screen.
  uint16_t cover_x = 0;
  uint16_t cover_y = 0;
  uint16_t cover_w = 0;
  uint16_t cover_h = 0;
};

// Asks the ui task to pin the frame now shown and waits up to `wait_ms` (httpd task).  On Ok `out`
// describes the frame and the caller must call capture_end(); on any other result nothing is held.
Capture capture_begin(Frame &out, uint32_t wait_ms);
// Copies the current Secret Key cover of the pin into the cover fields of `out` (httpd task, between capture_begin()
// and capture_end()): the ui task widens it while the pin lasts, so it is read again for every slice.
void capture_cover(Frame &out);
// true while the pinned frame is still intact; called after copying a part of it and before the
// copy is used (seqlock read side: a copy made before a false result may be torn).
bool capture_intact();
// Opens one slice read of the pinned frame (httpd task, between capture_begin() and capture_end()).  false: the
// ui task is rendering into the frame now (PARTIAL only) - block briefly and try again.  On true call
// capture_slice_end() right after the slice is read.
bool capture_slice_begin();
// Closes the slice of capture_slice_begin(); the ui task may render again.
void capture_slice_end();
// Releases the pin of capture_begin() (also after the ui task revoked it).
void capture_end();

// Result of touch_claim().
enum class TouchSlot : uint8_t
{
  Ok,       // the slot is claimed: fill the buffer, then touch_commit() or touch_cancel()
  Busy,     // another trace is being written or replayed
  NoScreen, // the ui task does not run
  NoMemory, // no memory for the trace buffer
};

// Claims the trace slot for the httpd task: on Ok `points` is the module's buffer of `cap` points
// (cfg::kScreenTouchMaxPoints, PSRAM, allocated on the first claim and kept).  Any task, one writer at a time.
TouchSlot touch_claim(touch_replay::Point *&points, uint16_t &cap);
// Publishes `count` (>= 2) valid points of the claimed buffer to the ui task, which replays them.
void touch_commit(uint16_t count);
// Gives back a claimed slot without a trace (the request was refused).
void touch_cancel();

// Executes asynchronous SmartPanel background tasks (allocations, frees, decoding).
// Called periodically in the app task loop.
void background_step();

// Load state of the SmartPanel skin background (Z-201) for the dashboard.
struct BackgroundStatus
{
  char skin[16] = {};          // requested skin id, empty when none (service screen)
  bool ready = false;          // background of the request shown
  bool failed = false;         // the loader gave up on the request
  uint8_t attempts = 0;        // load attempts of the request
  const char *error = "none";  // smartpanel_background::load_error_code() of the last failed attempt
};

// Copy of the load state.  Any task.
BackgroundStatus background_status();

// True when a SmartPanel screen buffer got no PSRAM this boot (fault display.spNoMemory).  Linked only with the
// display and smartpanel features.  Any task.
bool smartpanel_no_memory();

} // namespace ui
