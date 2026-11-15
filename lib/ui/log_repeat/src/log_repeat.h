#pragma once

// Repeat filter of forwarded log lines (Z-933, esp32-cpp.md §Logging: a repeated condition is logged once).
// A library that logs from a draw or layout path (LVGL) repeats the same warning every frame; the filter passes a
// line only when it differs from the previous one and reports how many copies of the previous line it held back.
// No module state; one object per log source, used by its owner task only (LVGL: the ui task).

#include <cstddef>
#include <cstdint>

namespace log_repeat
{

// Result of Filter::feed().
struct Verdict
{
  bool log = false;          // true: log the new line
  std::uint32_t skipped = 0; // copies of the previous line held back since it was logged (report before the new one)
};

// Remembers the last line (cut to kKeep characters for the comparison) and counts its repeats.
class Filter
{
public:
  // Characters of a line compared; longer lines that agree in these count as repeats.
  static constexpr std::size_t kKeep = 95;

  // Judges `text` (nullptr counts as ""): a repeat of the last line is counted and not logged; another line is logged
  // and the count of the held-back repeats of the previous line is returned with it.
  Verdict feed(const char *text);

  // Repeats of the last line held back so far.
  std::uint32_t pending() const { return repeats_; }

private:
  char last_[kKeep + 1] = {};
  bool have_ = false;
  std::uint32_t repeats_ = 0;
};

} // namespace log_repeat
