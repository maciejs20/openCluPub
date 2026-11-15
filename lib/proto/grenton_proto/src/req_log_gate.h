#pragma once

// Log rate limit of unanswered req: frames (Z-862, audit A3-06): the reason and the whole body of a req: that gets no
// answer are logged only when the condition (reason, detail, body) differs from the last logged one; repeats are
// counted and reported in one line when the condition changes or a req: is answered again (esp32-cpp.md §Logging:
// repeated conditions logged once).  No hardware, no logging; one owner thread (the grenton task), no locks.

#include <cstdint>
#include <string_view>

namespace grenton::proto
{

// What the caller logs for one unanswered req:.
struct ReqLogDecision
{
  // true – log the reason and the body; false – a repeat of the last logged condition, counted only.
  bool log = false;
  // Repeats of the previous condition not logged since it was logged (report them first when non-zero).
  std::uint32_t repeats = 0;
};

// "Already reported" state of the unanswered req: log.
class ReqLogGate
{
public:
  // Records an unanswered req: with its reason `why`, optional `detail` and `body`; returns whether to log it and
  // how many repeats of the previous condition went unlogged.
  ReqLogDecision on_unanswered(std::string_view why, std::string_view detail, std::string_view body);
  // Records an answered req:: the next unanswered one is logged again.  Returns the repeats not logged since the last
  // logged condition (0 when none or nothing was reported).
  std::uint32_t on_answered();

private:
  bool reported_ = false;
  std::uint32_t hash_ = 0;
  std::uint32_t repeats_ = 0;
};

} // namespace grenton::proto
