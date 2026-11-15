// Log rate limit of unanswered req: frames (see req_log_gate.h).

#include "req_log_gate.h"

namespace grenton::proto
{
namespace
{
// FNV-1a 32-bit parameters (offset basis and prime of the published algorithm).
constexpr std::uint32_t kFnvBasis = 2166136261u;
constexpr std::uint32_t kFnvPrime = 16777619u;

// Folds `text` and a separator byte into the FNV-1a hash `h` (the separator keeps "ab"+"c" apart from "a"+"bc").
// Returns the new hash.
std::uint32_t fold(std::uint32_t h, std::string_view text)
{
  for (const char c : text)
  {
    h = (h ^ static_cast<std::uint8_t>(c)) * kFnvPrime;
  }
  return (h ^ 0xffu) * kFnvPrime;
}
} // namespace

// Logs a new condition (reporting the repeats of the previous one) and counts a repeat of the logged one.
ReqLogDecision ReqLogGate::on_unanswered(std::string_view why, std::string_view detail, std::string_view body)
{
  const std::uint32_t h = fold(fold(fold(kFnvBasis, why), detail), body);
  if (reported_ && h == hash_)
  {
    ++repeats_;
    return {};
  }
  ReqLogDecision d;
  d.log = true;
  d.repeats = repeats_;
  reported_ = true;
  hash_ = h;
  repeats_ = 0;
  return d;
}

// Clears the reported condition and hands back its unlogged repeats.
std::uint32_t ReqLogGate::on_answered()
{
  const std::uint32_t repeats = repeats_;
  reported_ = false;
  repeats_ = 0;
  return repeats;
}

} // namespace grenton::proto
