// Purpose: the Lua-free ReadableResult formatter of both engines (F-32, see readable_value.h).  Pure logic.

#include "readable_value.h"

#include <cstdio>
#include <cstring>

#include "clu_number.h"

namespace grenton::runtime
{
namespace
{

// Copies a String value; -1 when it does not fit with its NUL (out stays "").
int copy_text(const ReadableValue &v, char *out, std::size_t cap)
{
  if (v.len + 1 > cap || (v.text == nullptr && v.len > 0))
  {
    return -1;
  }
  if (v.len > 0)
  {
    std::memcpy(out, v.text, v.len);
  }
  out[v.len] = '\0';
  return static_cast<int>(v.len);
}

} // namespace

// See readable_value.h.  snprintf writes as much as fits; a cut text is refused as a whole.
int format_readable_value(const ReadableValue &v, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return -1;
  }
  out[0] = '\0';
  int written = 0;
  switch (v.kind)
  {
  case ReadableKind::Boolean:
    written = std::snprintf(out, cap, "%s", v.flag ? "true" : "false");
    break;
  case ReadableKind::Number:
    written = clu_readable_number(v.number, out, cap);
    break;
  case ReadableKind::String:
    return copy_text(v, out, cap);
  case ReadableKind::Reference:
    // The CLU writes the pointer as bare lower-case hex ("table: 701eb5f0", Z-589), like tostring() (lua_compat_c.h).
    written = std::snprintf(out, cap, "%s: %lx", v.text != nullptr ? v.text : "?",
                            static_cast<unsigned long>(v.pointer));
    break;
  default:
    written = std::snprintf(out, cap, "nil");
    break;
  }
  if (written < 0 || static_cast<std::size_t>(written) >= cap)
  {
    out[0] = '\0';
    return -1;
  }
  return written;
}

} // namespace grenton::runtime
