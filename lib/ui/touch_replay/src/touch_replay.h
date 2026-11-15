#pragma once

// Touch gesture of the web screen preview (POST /api/screen/touch, docs/api.md "Obraz ekranu"): the page
// records a pointer trace (press, moves, release) in panel pixels with time offsets from the press; the
// firmware checks it here and the ui task replays it as touch input with the same timing, merged with the
// real touch controller.  Pure logic: no LVGL, no hardware, no clock of its own (times come from the caller).
//
// Invariants of a valid trace (parse_trace): at least 2 points (first = press, last = release), at most
// Limits::max_points; every coordinate inside the screen; the first time is 0, times never go back and the
// last one is at most Limits::max_ms.
//
// Threads: parse_trace() and trace_error_text() from any task; a Replay object belongs to one task (the ui
// task) and is not shared.

#include <ArduinoJson.h>

#include <cstdint>

namespace touch_replay
{

// One point of the trace: panel pixels and milliseconds since the press.
struct Point
{
  uint16_t x = 0;
  uint16_t y = 0;
  uint16_t t = 0;
};

// Limits of a trace: screen size in pixels, most points, longest duration from press to release.
struct Limits
{
  uint16_t width = 0;
  uint16_t height = 0;
  uint16_t max_points = 0;
  uint16_t max_ms = 0;
};

// Result of parse_trace().
enum class TraceError : uint8_t
{
  Ok,
  NotList,      // "points" missing or not an array
  TooFew,       // fewer than 2 points
  TooMany,      // more than Limits::max_points (or than the output buffer holds)
  BadPoint,     // a point is not an object with whole non-negative numbers x, y, t
  OffScreen,    // x >= width or y >= height
  FirstNotZero, // the press has t other than 0
  TimeBack,     // a point is earlier than the one before it
  TooLong,      // the release is later than Limits::max_ms
};

// Checks the "points" array of the request body and copies it into `out` (room for `cap` points).
// Returns Ok and the number of points in `count`; on any other result `count` is 0 and `out` may hold a
// partial copy.
TraceError parse_trace(JsonVariantConst points, const Limits &limits, Point *out, uint16_t cap, uint16_t &count);

// Polish message of a refused trace for the API error (nullptr for Ok).
const char *trace_error_text(TraceError error);

// State of the virtual finger at one moment.
struct Sample
{
  bool pressed = false;
  uint16_t x = 0;
  uint16_t y = 0;
};

// Virtual finger of a valid trace `points[0..count)` at `elapsed_ms` after the press: pressed until the
// time of the last point, position linearly interpolated between the two points around `elapsed_ms`; at
// and after the last time released at the last point.
Sample sample_at(const Point *points, uint16_t count, uint32_t elapsed_ms);

// Replay of one trace in real time.  The press starts at the first next() call, so it is always
// reported at least once, even for a trace whose release has t = 0; then next() follows sample_at().
class Replay
{
public:
  // Arms a replay of the valid trace `points[0..count)`; the array must stay unchanged until the replay
  // ends (active() false).
  void start(const Point *points, uint16_t count);
  // true from start() until next() reported the release or abort() was called.
  bool active() const { return active_; }
  // Finger state at `now_ms` (any wrapping millisecond clock).  The call that reports the release ends
  // the replay.  Without an active replay: released at 0, 0.
  Sample next(uint32_t now_ms);
  // Ends the replay at once (a real touch took over).
  void abort() { active_ = false; }

private:
  const Point *points_ = nullptr;
  uint16_t count_ = 0;
  bool active_ = false;
  bool started_ = false;
  uint32_t start_ms_ = 0;
};

// One reading of the real touch controller: `ok` = the read worked (or there is no controller, so no
// finger can be down), `down` = a finger touches at x, y (panel pixels).
struct Input
{
  bool ok = false;
  bool down = false;
  uint16_t x = 0;
  uint16_t y = 0;
};

// Pointer state for the input device after merging the real touch with the replay.
struct Merged
{
  bool ok = false;       // the state is known (a failed real read without a replay is not)
  bool down = false;     // pressed
  uint16_t x = 0;
  uint16_t y = 0;
  bool aborted = false;  // this reading ended the replay because a real finger touched
  bool finished = false; // this reading reported the release of the replay
};

// Merges one real reading with the replay at `now_ms`: a real finger always wins and aborts a running
// replay; otherwise a running replay gives the state; without a replay the real reading is passed on.
Merged merge(const Input &real, Replay &replay, uint32_t now_ms);

// Outcome of one read of the real touch controller (mirrors gt911::ReadResult).
enum class ReadOutcome : uint8_t
{
  Error,    // I2C error: state unknown
  NotReady, // no new frame: state unchanged
  Frame,    // a new frame: finger down or lifted
};

// Limits of TouchFilter (cfg::kTouchFailReleaseReads, kTouchBackoffAfter, kTouchBackoffMs).
struct FilterLimits
{
  uint8_t fail_release_reads = 0; // consecutive errors after which a held finger counts as lifted
  uint8_t backoff_after = 0;      // consecutive errors after which the controller is polled once per backoff_ms
  uint32_t backoff_ms = 0;
};

// Turns the raw controller reads into the Input of merge().  A failed or not-ready read keeps the previous state; only
// a new frame with 0 points releases (Input ok and not down: a real release).  After `fail_release_reads` consecutive
// errors the finger counts as lifted with ok = false (the state is unknown, so a swallowed touch stays swallowed)
// until the next frame.  After `backoff_after` consecutive errors the controller is polled once per `backoff_ms` and
// failed() is true; the first frame or not-ready answer restores it.  One object per task (the ui task).
class TouchFilter
{
public:
  explicit constexpr TouchFilter(const FilterLimits &limits) : limits_(limits) {}

  // True when the controller should be read at `now_ms` (always, except while backed off within the interval).
  bool poll_due(uint32_t now_ms) const
  {
    return errors_ < limits_.backoff_after || now_ms - last_poll_ms_ >= limits_.backoff_ms;
  }
  // Takes one read at `now_ms`: outcome `r`, and for a Frame whether a finger is `down` at x, y.  Returns the state.
  Input update(ReadOutcome r, bool down, uint16_t x, uint16_t y, uint32_t now_ms);
  // State when no read was due (backed off): unchanged.
  const Input &state() const { return last_; }
  // True while backed off (the touch controller counts as failed).
  bool failed() const { return errors_ >= limits_.backoff_after; }

private:
  FilterLimits limits_;
  Input last_{true, false, 0, 0};
  uint8_t errors_ = 0;
  uint32_t last_poll_ms_ = 0;
};

} // namespace touch_replay
