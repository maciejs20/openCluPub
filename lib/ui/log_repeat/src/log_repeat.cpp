// Repeat filter of forwarded log lines (lib/ui/log_repeat, Z-933); see log_repeat.h.

#include "log_repeat.h"

#include <cstring>

namespace log_repeat
{

// Compares `text` with the remembered line; see the header for the result.
Verdict Filter::feed(const char *text)
{
  const char *t = text != nullptr ? text : "";
  if (have_ && std::strncmp(last_, t, kKeep) == 0)
  {
    ++repeats_;
    return Verdict{false, 0};
  }
  const Verdict v{true, repeats_};
  std::strncpy(last_, t, kKeep);
  last_[kKeep] = '\0';
  have_ = true;
  repeats_ = 0;
  return v;
}

} // namespace log_repeat
