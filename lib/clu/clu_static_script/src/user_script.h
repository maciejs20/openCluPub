#pragma once

// Content check of user.lua for the static engine (LITE, A-101): user.lua is stored but never run, and the operator
// decided on 2026-10-19 that this is an anomaly only when the file holds something a CLU would run.  The scanner
// reads the file in chunks split anywhere and tells whether anything other than Lua blanks (space, tab, CR, LF, VT,
// FF), empty statements `;`, short comments `-- ...` and long comments `--[[ ... ]]` / `--[==[ ... ]==]` is in it.
// A long comment left open at the end is a Lua error on the CLU (`require "user"` fails), so it counts as content.
// The result goes to note_user_script() (static_program.h).
// Pure logic, no buffer (a byte state machine of a few bytes); one scanner per file, not shared between tasks.

#include <cstdint>
#include <string_view>

namespace grenton::static_script
{

class UserScriptScanner
{
public:
  // Takes the next bytes of user.lua.
  void feed(std::string_view chunk);

  // Ends the file and returns has_statements(); call once after the last feed().
  bool finish();

  // The bytes read so far hold a statement (anything but blanks, `;` and comments).
  bool has_statements() const { return content_; }

private:
  // Where the scanner is between two bytes.
  enum class State : std::uint8_t
  {
    Code,         // outside comments
    Dash,         // one '-' read in code
    CommentStart, // "--" read: a long bracket may follow
    LongOpen,     // "--[" and `level_` '=' read
    Short,        // inside a short comment, up to LF
    Long,         // inside a long comment of `level_`
    LongClose,    // inside a long comment, ']' and `closing_` '=' read
  };

  // One byte in each state.
  void code_byte(char c);
  void comment_start_byte(char c);
  void long_open_byte(char c);
  void long_close_byte(char c);
  void byte(char c);

  State state_ = State::Code;
  std::uint16_t level_ = 0;   // '=' of the long bracket that opened the comment
  std::uint16_t closing_ = 0; // '=' read after the ']' that may close it
  bool content_ = false;
};

} // namespace grenton::static_script
