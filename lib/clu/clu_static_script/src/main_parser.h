#pragma once

// Streaming parser of main.lua for the static engine (LITE, A-100, A-101): main.lua of an Object Manager project has
// one fixed shape (an OM-generated main.lua):
//
//   require "user"            -- A-101: user.lua is not run; its line is kept for note_user_script()
//   require "om"
//   function checkAlive()
//   return "<id>"             -- the answer to OM's checkAlive() (docs/grenton.md F-39), kept in Program
//   end
//   SYSTEM.Init()
//   repeat
//   SYSTEM.Loop()
//   until 1==2
//
// with `collectgarbage("collect")` lines between the top-level statements.  Any other line is an anomaly; a missing
// part is one Missing anomaly (line 0) at the end.  Program::main_complete is true when every part was read.
// Memory: the caller's line buffer; not shared between tasks.

#include <cstdint>
#include <string_view>

#include "line_reader.h"
#include "lua_lexer.h"
#include "static_program.h"

namespace grenton::static_script
{

class MainParser
{
public:
  // Fills the main.lua part of `program` (check_alive, main_complete, anomalies with File::Main).
  MainParser(Program &program, char *line_buf, std::uint16_t line_cap) : p_(program), reader_(line_buf, line_cap) {}

  // Takes the next bytes of main.lua.
  void feed(std::string_view chunk);

  // Ends the file; call once after the last feed().
  void finish();

private:
  // Handles the line the reader just ended.
  void on_line();
  // The `return "<id>"` line of checkAlive(); false when the line has another shape.
  bool read_check_alive();

  Program &p_;
  LineReader reader_;
  Tokens tokens_{};
  std::uint8_t step_ = 0; // next part of the fixed shape
};

} // namespace grenton::static_script
