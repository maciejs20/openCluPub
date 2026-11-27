#pragma once

// Emit helpers shared by the area evaluators of fault_eval*.cpp (internal to lib/diag/diag_faults). Pure: any task.

#include <cstdint>

#include "fault_eval.h"

namespace faults::detail
{

// Hands `code` with `source` to `sink` when `on`.
inline void emit(Sink &sink, bool on, uint8_t code, const char *source)
{
  if (on)
  {
    sink.add(code, source);
  }
}

// Hands one instance of `code` per name of `names` to `sink`, and the names the list could not hold as its rest.
inline void emit_names(Sink &sink, const Names &names, uint8_t code)
{
  for (uint8_t i = 0; i < names.count && i < kMaxNames; ++i)
  {
    sink.add(code, names.name[i]);
  }
  if (names.extra > 0)
  {
    sink.more(code, names.extra);
  }
}

} // namespace faults::detail
