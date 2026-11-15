/* snprintf wrapper of the Lua build (Z-589, lua_compat_c.h): the pointer text like the CLU, everything else
 * unchanged.  Compiled as part of this library, not of Lua; the #undef keeps the real snprintf even if the forced
 * include reached this file.  Any thread. */

#include "lua_compat_c.h"

#include <stdarg.h>
#include <stdint.h>
#include <string.h>

#undef snprintf

/* "%p" alone -> "%lx" of the address (the CLU form, e.g. "701eb5f0"); any other format goes to vsnprintf. */
int clu_lua_snprintf(char *buf, size_t size, const char *format, ...)
{
  va_list args;
  int written;
  va_start(args, format);
  if (format != NULL && strcmp(format, "%p") == 0)
  {
    const void *p = va_arg(args, const void *);
    written = snprintf(buf, size, "%lx", (unsigned long)(uintptr_t)p);
  }
  else
  {
    written = vsnprintf(buf, size, format, args);
  }
  va_end(args);
  return written;
}
