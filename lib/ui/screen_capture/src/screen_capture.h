#pragma once

// Screen image for the web page (GET /api/screen, docs/api.md): the pure logic of the transfer.
//
// The firmware sends the frame the panel shows as a 16-byte header and the pixels packed with the
// lossless run-length code below; the browser unpacks them and converts them to PNG.  This module
// holds what does not touch the hardware: the header format, the pixel code, the plan of the chunks
// the frame is packed and sent in, the ETag and its If-None-Match comparison (the display state shown on
// the page comes from lib/ui/ui_display_state), the decision of the ui task about a pinned frame and the
// paced slice capture (0.2.8).  The packing into a PSRAM snapshot, the pinning and the sending live in
// src/ui and src/web.
//
// Header (all numbers little-endian):
//   0  4 B  magic "PSCR"
//   4  1 B  header version (kHeaderVersion)
//   5  1 B  pixel format (PixelFormat; 1 = RGB565, 16-bit little-endian words)
//   6  2 B  width [px]
//   8  2 B  height [px]
//   10 1 B  pixel encoding (Encoding; 0 = raw, 1 = run-length code)
//   11 1 B  reserved, 0
//   12 4 B  frame number (the counter of frames the ui task has shown)
// Pixels follow in rows from the top, no padding: width * height * 2 bytes when raw, or the
// run-length code of those bytes (it must unpack to exactly width * height pixels).
//
// Run-length code (Encoding::Rle), a sequence of tokens over 16-bit pixels:
//   0LLLLLLL                    literal: L + 1 pixels (1..128) follow, 2 bytes each
//   10LLLLLL P P                short run: pixel P repeated L + 2 times (2..65)
//   11LLLLLL LLLLLLLL P P       long run: pixel P repeated L + 66 times (66..16449), L big-endian
// A flat LVGL screen packs to a few per cent of the raw frame (one 800-pixel row of one colour is a
// single 4-byte token); the worst case (noise) grows by one byte per 128 pixels (rle_bound).
//
// Threads: pure functions without state; callable from any task and on the PC (native tests).

#include <cstddef>
#include <cstdint>

#include "ui_display_state.h"

namespace screen_capture
{

constexpr size_t kHeaderBytes = 16;
constexpr uint8_t kHeaderVersion = 1;
// "PSCR": Panel SCReen.
constexpr uint8_t kMagic[4] = {'P', 'S', 'C', 'R'};

enum class PixelFormat : uint8_t
{
  Rgb565 = 1, // 16-bit words, little-endian: bits 15..11 red, 10..5 green, 4..0 blue
};

// Bytes of one pixel of `format`.
constexpr size_t bytes_per_pixel(PixelFormat)
{
  return 2;
}

// How the pixels after the header are stored.
enum class Encoding : uint8_t
{
  Raw = 0, // width * height pixels as they are
  Rle = 1, // run-length code (see the top of this file); the firmware always sends this one
};

struct FrameHeader
{
  uint16_t width = 0;
  uint16_t height = 0;
  uint32_t seq = 0;
  PixelFormat format = PixelFormat::Rgb565;
  Encoding encoding = Encoding::Raw;
};

// Writes the header of `h` into `out`.
void encode_header(const FrameHeader &h, uint8_t (&out)[kHeaderBytes]);
// Reads a header from `data` (`len` bytes).  false: too short, wrong magic, unknown version, format
// or encoding, or a zero width or height; `out` is then unchanged.
bool decode_header(const uint8_t *data, size_t len, FrameHeader &out);

// Longest literal token of the run-length code (pixels).
constexpr size_t kRleLiteralMax = 128;

// Longest output of rle_encode() for `pixels` pixels packed in one call: raw size plus one byte
// per 128 pixels plus 2 (one literal token byte per 128 pixels, the last token rounded up by one).
constexpr size_t rle_bound(size_t pixels)
{
  return 2 * pixels + pixels / kRleLiteralMax + 2;
}
// Output bound for `pixels` pixels packed in calls of at most `chunk_pixels` each (runs do not cross
// calls): what a snapshot buffer must hold.  chunk_pixels 0 counts as one call.  The per-128 bytes
// never add up to more than for one call, the +2 of each call does.
constexpr size_t rle_bound_chunked(size_t pixels, size_t chunk_pixels)
{
  const size_t calls = chunk_pixels == 0 || pixels == 0 ? 1 : (pixels + chunk_pixels - 1) / chunk_pixels;
  return 2 * pixels + pixels / kRleLiteralMax + 2 * calls;
}

// ---- Half-size preview (Z-160, operator decision 2026-10-12) ----
// The web preview is sent at half the width and half the height (800 x 480 -> 400 x 240); the page
// scales it up.  Each preview pixel is the rounded mean of a 2 x 2 block of the frame, per channel:
// a one-pixel line or text stroke stays visible (dimmed) instead of vanishing as it can when every
// second pixel is taken, and the read of the frame costs the same either way (rows are read through
// the cache in whole lines).

// Preview size of a frame dimension (an odd last row or column is left out).
constexpr uint16_t half_size(uint32_t full)
{
  return static_cast<uint16_t>(full / 2);
}
// Downscales `rows` full rows of `width` RGB565 pixels at `px` (2 bytes each, as stored) into
// half_size(rows) rows of half_size(width) pixels at `out` (2 x 2 mean, see above).  Returns the
// pixels written; 0 when an argument is null, `width` or `rows` is below 2, or `cap` is smaller than
// the output.
size_t downscale_2x2(const uint8_t *px, size_t width, size_t rows, uint8_t *out, size_t cap);
// Bytes of the room for one downscaled chunk of `lines` full rows of a `width`-pixel frame.
constexpr size_t half_chunk_bytes(uint32_t width, uint32_t lines)
{
  return static_cast<size_t>(half_size(width)) * half_size(lines) * 2;
}
// Snapshot buffer of a half-size preview of a `width` x `height` frame packed `lines` full rows per
// call: the header, the worst-case run-length code of the preview and the room for one downscaled
// chunk.  800 x 480 in 8-row chunks: 16 + (192000 + 750 + 2 * 60) + 3200 = 196 086 B.
constexpr size_t half_snapshot_bytes(uint32_t width, uint32_t height, uint32_t lines)
{
  return kHeaderBytes +
         rle_bound_chunked(static_cast<size_t>(half_size(width)) * half_size(height),
                           static_cast<size_t>(half_size(width)) * half_size(lines)) +
         half_chunk_bytes(width, lines);
}
// Area of the full frame covered in the preview of a viewer without a session (Z-916, op. 2026-11-05: the Secret Key
// line of the service screen); full-frame pixels, `w` or `h` 0 = nothing to cover.
struct Rect
{
  uint16_t x = 0;
  uint16_t y = 0;
  uint16_t w = 0;
  uint16_t h = 0;
};
// Smallest area holding both `a` and `b`; an empty area (w or h 0) adds nothing, so two empty areas give an empty one.
// Used while a capture is pinned: the cover only widens when the Secret Key line moves or appears between slices.
// Coordinates past 65535 are clamped.
Rect rect_union(const Rect &a, const Rect &b);
// Paints black every preview pixel of one downscaled chunk that takes any part of `r`: the chunk holds
// half_size(full_rows) rows of `half_width` pixels at `half` (2 bytes each) made from the full rows starting at
// `first_full_row` (even).  A 2 x 2 block touched by the area is covered whole, so no mean keeps a trace of it.
// Returns the pixels painted; 0 when `half` is null or the area misses the chunk.
size_t cover_half_chunk(uint8_t *half, size_t half_width, size_t first_full_row, size_t full_rows, const Rect &r);
// Packs `count` RGB565 pixels at `px` (2 bytes each, as stored) into `out` with the run-length code.
// Returns the bytes written; 0 when `count` is 0, an argument is null or `cap` < rle_bound(count)
// (`out` may then be partly written).
size_t rle_encode(const uint8_t *px, size_t count, uint8_t *out, size_t cap);

// Chunks of a frame copy: `count` chunks of `chunk` bytes, the last one may be shorter.
struct ChunkPlan
{
  size_t total = 0;
  size_t chunk = 0;
  size_t count = 0;
};

// Plan for `total` bytes in chunks of `lines` rows of `row_bytes` each.  Lines 0 or a chunk larger
// than the frame give one chunk of the whole frame; total 0 gives no chunks.
ChunkPlan plan_chunks(size_t total, size_t row_bytes, uint32_t lines);
// Offset and length of chunk `index` of `plan`; false for an index past the last chunk.
bool chunk_at(const ChunkPlan &plan, size_t index, size_t &offset, size_t &length);

// Quoted ETag of frame `seq` of the run `boot_id` ("\"0badf00d-42\"").  The boot id keeps a frame
// number of an earlier run from matching after a restart.  false when `cap` is too small.
bool format_etag(uint32_t boot_id, uint32_t seq, char *out, size_t cap);
// true when the If-None-Match value `header` names `etag`: "*", one tag or a comma-separated list,
// weak tags (W/"...") compared by their opaque part (RFC 9110 weak comparison).  nullptr or empty
// header -> false.
bool etag_matches(const char *header, const char *etag);

// Display state of the page (lib/ui/ui_display_state), re-exported for the screen code.
using ui_display_state::DisplayState;
using ui_display_state::display_has_backlight;
using ui_display_state::display_state;
using ui_display_state::display_state_name;
using ui_display_state::force_service_screen;
using ui_display_state::ready_check_hw;

// Pin of a frame between the httpd task (asks, copies, releases) and the ui task (pins, holds back
// renders into it, revokes).  Stored in one atomic byte in src/ui.
enum class PinState : uint8_t
{
  Idle = 0,  // no transfer
  Requested, // httpd asks for the frame now shown
  Pinned,    // ui pinned the shown frame; DIRECT: not drawn into while pinned, PARTIAL: not while a slice is open
  Revoked,   // ui took the frame back (held too long); the copy is no longer valid
  NoFrame,   // ui has not shown any frame yet
};

// What the ui task does before a render while a frame is pinned.
enum class PinStep : uint8_t
{
  Render, // no slice of the pinned frame is being read: draw normally
  Hold,   // the httpd task reads a slice of the single frame the render would copy into: skip it this loop
  Revoke, // held for `max_hold_ms`: take the frame back, then draw
};

// Decision for a render while a slice of the pinned frame is open (`slice_open`, 0.2.8) after the renders were held
// for `held_ms` in a row.  Without an open slice the render never waits.
PinStep pin_step(bool slice_open, uint32_t held_ms, uint32_t max_hold_ms);

// What the ui task does at the top of a pass about a display stop for a restart or deep sleep (Z-581, 0.5.1).
enum class DisplayStopStep : uint8_t
{
  Run,     // no stop requested: the normal pass
  Wait,    // stop requested, but the httpd task reads a slice of the frame the driver would free: skip this pass
  Stop,    // stop the panel now (nothing else in this pass)
  Stopped, // the panel is stopped: no LVGL, no render, only the watchdog feed
};

// Decision from the stop request (`requested`), whether the panel is already stopped (`stopped`) and whether a slice
// of the shown frame is open (`slice_open`).  Stopped wins over everything; a request waits only for an open slice.
DisplayStopStep display_stop_step(bool requested, bool stopped, bool slice_open);

// ---- Paced capture with a pin per slice (0.2.8, Z-200) ----
// The httpd task reads the pinned frame in slices of a few rows with a short block after each, so the PSRAM
// bandwidth it takes stays far below what the LCD bounce-buffer refills need (one PSRAM bus for both cores).
// DIRECT: the whole shown frame stays pinned, as before (renders go into the other frame).  PARTIAL: the single
// panel frame is protected only while one slice is read; the ui task may render between slices, so one image
// may combine two consecutive screen states (each slice is consistent, no tearing inside a slice).

// Number of slices of `lines` rows in a frame of `height` rows (the last one may be shorter); `lines` 0
// counts as one slice of the whole frame, `height` 0 as no slice.
constexpr uint32_t slice_count(uint32_t height, uint32_t lines)
{
  if (height == 0)
  {
    return 0;
  }
  return lines == 0 || lines >= height ? 1 : (height + lines - 1) / lines;
}
// Lower bound of a paced capture [ms]: one block of `pause_ms` after each of the slices of slice_count().
constexpr uint32_t paced_capture_min_ms(uint32_t height, uint32_t lines, uint32_t pause_ms)
{
  return slice_count(height, lines) * pause_ms;
}

// Start of one slice read by the httpd task.
enum class SliceStart : uint8_t
{
  Read,    // the slice is protected: read it now, then close it
  Wait,    // the ui task is rendering into the frame: block briefly and try again
  Timeout, // `budget_ms` passed without a free moment: give the image up
};

// Decision after an attempt to open a slice (`opened` = the ui task was not rendering) after `waited_ms` of
// trying.  An open slice wins over the budget at the same check.
SliceStart slice_start(bool opened, uint32_t waited_ms, uint32_t budget_ms);


// One check of the wait for a woken screen: every preview request wakes a sleeping screen first
// (operator decision 2026-10-13, variant B, also for the page's automatic refresh).
enum class WakeWait : uint8_t
{
  Ready,   // the screen was already on, or it is on again and showed a new frame
  Wait,    // not yet: check again after a pause
  Timeout, // `budget_ms` passed without a new frame
};

// Decision after `elapsed_ms` of waiting: `awake_at_request` = the ui rendered already when the wake was
// asked (nothing to wait for), `awake_now` = the ui renders now, `seq_at_request` / `seq_now` = the frame
// counter then and now (a new frame = the counter changed).  Ready wins over Timeout at the same check.
WakeWait wake_wait(bool awake_at_request, bool awake_now, uint32_t seq_at_request, uint32_t seq_now,
                   uint32_t elapsed_ms, uint32_t budget_ms);

// Result of one socket send of the preview response (0.2.7): each call blocks at most the short socket
// send timeout (cfg::kScreenSendStepMs), so the handler feeds the request watchdog between calls.
enum class SendAttempt : uint8_t
{
  Progress, // some bytes went out
  Stalled,  // the socket timeout passed without a byte (no TCP window or no transmit memory)
  Error,    // the connection failed
};

// What the handler does after one send.
enum class SendStep : uint8_t
{
  Continue, // feed the watchdog and send the rest
  Done,     // every byte is out
  Failed,   // the connection failed: close it
  TimedOut, // `budget_ms` of sending passed: close it, the page gets no partial image
};

// Decision after a send `attempt` with `sent` of `total` bytes out after `elapsed_ms` of sending.  Error wins,
// then Done (the last byte went out in time), then TimedOut at `elapsed_ms` >= `budget_ms`.
SendStep send_step(SendAttempt attempt, size_t sent, size_t total, uint32_t elapsed_ms, uint32_t budget_ms);

} // namespace screen_capture
