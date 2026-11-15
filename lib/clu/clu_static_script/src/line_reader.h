#pragma once

// Streaming line splitter of the static engine parsers (om_parser.h, main_parser.h): takes a file in chunks split
// anywhere (also inside a CRLF) and hands out one line at a time in the caller's bounded buffer
// (`script_line_bytes` of the board spec, passed in: lib/ never sees the board).  LF, CR, CRLF and LFCR each end
// one line, as in the Lua 5.3 lexer.  Leading spaces and tabs are not kept.  A line whose kept bytes exceed the
// buffer keeps its first bytes and is marked too long.
// Pure logic, no allocation; one reader per parser, not shared between tasks.

#include <cstdint>
#include <string_view>

namespace grenton::static_script
{

class LineReader
{
public:
  // Lines go to `buf` (cap bytes, cap >= 1).
  LineReader(char *buf, std::uint16_t cap) : buf_(buf), cap_(cap) {}

  // Takes bytes of `chunk` up to and including the next line end and drops them from `chunk`; true = a line ended
  // (read it with text()/too_long()/number() before the next call).
  bool next(std::string_view &chunk);

  // Ends the last line of a file without a final LF; true = such a line (not blank) was pending.  Call once after
  // the last next().
  bool finish();

  // The line just ended, without leading and trailing spaces and tabs; writable (the lexer decodes strings in
  // place).  Valid until the next call of next()/finish().
  char *data() { return buf_ + start_; }
  std::uint16_t size() const { return static_cast<std::uint16_t>(end_ - start_); }
  std::string_view text() const { return std::string_view(buf_ + start_, end_ - start_); }

  // The line had more bytes than the buffer holds (text() is its beginning).
  bool too_long() const { return too_long_line_; }

  // 1-based number of the line just ended.
  std::uint32_t number() const { return number_; }

private:
  // Stores one byte of the current line (counts a byte that does not fit).
  void store(char c);
  // Closes the current line: trims it and starts the next one.
  void close_line();

  char *buf_;
  std::uint16_t cap_;
  std::uint16_t len_ = 0;      // bytes kept of the current line
  std::uint16_t start_ = 0;    // trimmed view of the ended line
  std::uint16_t end_ = 0;
  std::uint32_t number_ = 0;   // number of the ended line
  bool started_ = false;       // a byte other than a leading space or tab was seen in the current line
  char skip_ = 0;              // second byte of a CRLF / LFCR line end, dropped when it comes next (0 = none)
  bool too_long_ = false;      // the current line did not fit
  bool too_long_line_ = false; // the ended line did not fit
};

} // namespace grenton::static_script
