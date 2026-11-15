#pragma once

// First counting pass over om.lua for the static engine (LITE, operator 2026-10-19 RAM layout): how many objects
// and user variables the names block needs before the parse that resolves names (om_parser.h).  Every line shaped
// `NAME = OBJECT:new(` counts one object, every line `NAME = <literal>` (the OM declaration `x = 0 -- number`,
// Z-740) one variable with its name bytes; the count is exact for the files Object Manager writes and an upper
// bound for any other (a line inside a function or a name declared twice is counted too).  Lines longer than the
// buffer count nothing (the parser reports them).
// Pure logic; the line buffer is the caller's (`script_line_bytes`).  Not shared between tasks.

#include <cstdint>
#include <string_view>

#include "line_reader.h"
#include "lua_lexer.h"

namespace grenton::static_script
{

// What count_names saw.
struct NameCounts
{
  std::uint32_t objects = 0;
  std::uint32_t vars = 0;
  std::uint32_t name_bytes = 0; // variable names with their NUL
};

class NameScan
{
public:
  // Lines go through `line_buf` (line_cap bytes, >= 1).
  NameScan(char *line_buf, std::uint16_t line_cap) : reader_(line_buf, line_cap) {}

  // Takes the next bytes of om.lua.
  void feed(std::string_view chunk);
  // Ends the file (the last line without LF) and returns the counts.
  NameCounts finish();

private:
  // Counts the line the reader just ended.
  void on_line();

  LineReader reader_;
  Tokens tokens_{};
  NameCounts counts_{};
};

} // namespace grenton::static_script
