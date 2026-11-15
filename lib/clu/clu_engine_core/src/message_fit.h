#pragma once

// Fits a Lua error text into a fixed buffer of the panel (req: detail, load error, log line) so that its cause stays
// visible.  Lua 5.3 coroutine.wrap prefixes the position of every level to an error that passes through it
// (auxwrap, luaL_where), so a deep recursion gives about 200 "(req):1: " prefixes before "C stack overflow"; a plain
// cut keeps only the prefixes.  The fit keeps the start and the end, joined by " … ".
//
// Lua-free (clu_engine_core): the static engine fits its texts the same way.
// Threads: any (pure function, no state).

#include <cstddef>

namespace grenton::runtime
{

// Joint between the kept start and the kept end of a text that did not fit (UTF-8 ellipsis between spaces).
inline constexpr const char kFitJoint[] = " \xE2\x80\xA6 ";

// Copies `src` (nullptr = "") into `dst` of `cap` bytes with its NUL.  A text that fits is copied whole; a longer
// one keeps its start, kFitJoint and its end (the end takes two thirds of the room after the joint), both cut on a
// UTF-8 character boundary.  With no room for the joint and one byte on each side the start is kept, cut on a
// character boundary.  Returns the length written (0 when `cap` is 0).
std::size_t fit_message(char *dst, std::size_t cap, const char *src);

} // namespace grenton::runtime
