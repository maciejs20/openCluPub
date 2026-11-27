#pragma once

// Log rate limit of repeated Lua runtime errors per source (Z-880): a handler that fails every 100 ms must not fill
// openClu's log.  The first error of a source is logged with its text; the same text again is only counted until
// `repeat_ms` passed since the source's last line, then logged once more with the count; a different text is logged
// at once unless the source had a line less than `change_gap_ms` ago (then counted like a repeat).  Counts still
// unlogged when a source falls silent are handed out by take_due() after `repeat_ms`.  The table of sources is
// given by the caller (its size is a board tuning value); when it is full the source seen longest ago is forgotten
// and its unlogged count is reported.  The text itself is compared through a hash, so the table holds no text.
//
// Lua-free (clu_engine_core): no hardware, no logging, no clock of its own (the caller passes the time).
// Threads: one owner (the task that logs), no locks.

#include <cstddef>
#include <cstdint>

namespace grenton::runtime
{

// Hash of an error text (FNV-1a, 32 bit) for the change check of ErrorLogLimit; nullptr hashes like "".
std::uint32_t error_text_hash(const char *text);

// Log line of one logged error into `out` of `cap` bytes: "lua error in <name> (<site>): <text>", with repeats
// "lua error in <name> (<site>, <repeats> more not logged): <text>"; the text is fitted (fit_message: start and end
// kept) into the room the rest leaves, so its cause stays visible.  nullptr name/site/text count as "".  Returns the
// length written (0 when `cap` is 0).
std::size_t format_error_line(char *out, std::size_t cap, const char *name, const char *site, std::uint32_t repeats,
                              const char *text);

// Log line of errors counted but not logged: "lua error in <name>: <repeats> more not logged".  Returns the length
// written (0 when `cap` is 0).
std::size_t format_error_count_line(char *out, std::size_t cap, const char *name, std::uint32_t repeats);

// What the caller logs for one error.
struct ErrorLogLine
{
  // true - log this error with its text now; false - counted only.
  bool log = false;
  // With `log`: errors of this source since its previous line that were not logged (reported with this line).
  std::uint32_t repeats = 0;
  // A source forgotten to make room had errors not logged: report `evicted_repeats` of `evicted_source` first.
  bool evicted = false;
  std::int32_t evicted_source = 0;
  std::uint32_t evicted_repeats = 0;
};

// Times of the limit in milliseconds.
struct ErrorLogTiming
{
  // Shortest time between two lines of one source when its text changed.
  std::uint32_t change_gap_ms = 0;
  // Time after a source's line before the same text (or a count of unlogged errors) is logged again.
  std::uint32_t repeat_ms = 0;
};

// One remembered source (table entry owned by the caller; zero-initialised = free).
struct ErrorLogSource
{
  bool used = false;
  std::int32_t source = 0;
  std::uint32_t hash = 0;      // hash of the text of the source's last line
  std::uint32_t logged_ms = 0; // time of the source's last line
  std::uint32_t last_ms = 0;   // time of the source's last error (eviction order)
  std::uint32_t pending = 0;   // errors since the last line that were not logged
};

// Per-source log limit over a caller-owned table of `cap` sources.
class ErrorLogLimit
{
public:
  // `table` of `cap` entries (nullptr or 0: nothing is remembered and every error is logged).
  ErrorLogLimit(ErrorLogSource *table, std::size_t cap, ErrorLogTiming timing);

  // Records `count` errors (0 counts as 1) of `source` whose text hashes to `hash`, at `now_ms`; the first of them
  // is the one logged when the result says so, the others count as repeats.
  ErrorLogLine on_error(std::int32_t source, std::uint32_t hash, std::uint32_t count, std::uint32_t now_ms);

  // One source whose unlogged errors are due at `now_ms` (`repeat_ms` after its last line): fills `source` and
  // `repeats`, clears its count and restarts its time; false when none is due.  Call until false.
  bool take_due(std::uint32_t now_ms, std::int32_t &source, std::uint32_t &repeats);

  // Forgets every source (a new project); unlogged counts are dropped.
  void reset();

private:
  // Entry of `source`, nullptr when it is not remembered.
  ErrorLogSource *find(std::int32_t source);
  // A free entry, else the one whose last error is oldest (its unlogged count reported in `line`); nullptr when the
  // table is empty.
  ErrorLogSource *claim(std::uint32_t now_ms, ErrorLogLine &line);

  ErrorLogSource *table_;
  std::size_t cap_;
  ErrorLogTiming timing_;
};

} // namespace grenton::runtime
