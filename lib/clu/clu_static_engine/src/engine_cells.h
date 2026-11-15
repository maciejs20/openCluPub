#pragma once

// Internal header of clu_static_engine: the flag bits of a feature cell and the size of a text cell, shared by the
// files that seed (engine_load.cpp) and read or write (engine_objects.cpp, engine_clu.cpp) the cells.  Not part of
// the public API.  Constants only; any task.

#include <cstddef>
#include <cstdint>

namespace grenton::static_engine::cells
{

// The cell holds a feature of the class table.
constexpr std::uint8_t kUsed = 1;
// The XML lets OM set it (can_set): a plain set writes it.
constexpr std::uint8_t kWritable = 2;
// Integer subtype (lua_pushinteger), else a float unless it is a flag or a text.
constexpr std::uint8_t kInt = 4;
// "confirmation" value type: read as a boolean.
constexpr std::uint8_t kBool = 8;
// "str" value type: the text of the cell's text slot.
constexpr std::uint8_t kText = 16;
// No text slot.
constexpr std::uint8_t kNoText = 0xFF;
// Bytes of a text cell with its NUL (kFeatureTextCap of the Lua engine, the CLU cell size).
constexpr std::size_t kTextCap = 48;

} // namespace grenton::static_engine::cells
