// Streaming line splitter (line_reader.h): bytes of any chunk split into bounded lines.

#include "line_reader.h"

namespace grenton::static_script
{

// Stores one byte of the current line; a leading space or tab is skipped, a byte beyond the buffer only marks the
// line too long.
void LineReader::store(char c)
{
  if (!started_ && (c == ' ' || c == '\t'))
  {
    return;
  }
  started_ = true;
  if (len_ < cap_)
  {
    buf_[len_++] = c;
  }
  else
  {
    too_long_ = true;
  }
}

// Closes the current line: trims trailing spaces and tabs (a CR ends a line, so none is stored), hands it out and
// starts the next line.
void LineReader::close_line()
{
  std::uint16_t end = len_;
  while (end > 0 && (buf_[end - 1] == ' ' || buf_[end - 1] == '\t'))
  {
    --end;
  }
  start_ = 0;
  end_ = end;
  too_long_line_ = too_long_;
  ++number_;
  len_ = 0;
  started_ = false;
  too_long_ = false;
}

// Takes bytes up to and including the next line end.  As inclinenumber of the Lua 5.3 lexer (llex.c), LF and CR each
// end a line, and an LF right after a CR (or a CR right after an LF) belongs to the same line end; that second byte
// is dropped on the next call, so a line end split between chunks gives the same lines (Z-865).
bool LineReader::next(std::string_view &chunk)
{
  std::size_t i = 0;
  while (i < chunk.size())
  {
    const char c = chunk[i++];
    const char skip = skip_;
    skip_ = 0;
    if (c == skip)
    {
      continue;
    }
    if (c == '\n' || c == '\r')
    {
      skip_ = c == '\n' ? '\r' : '\n';
      chunk.remove_prefix(i);
      close_line();
      return true;
    }
    store(c);
  }
  chunk = std::string_view();
  return false;
}

// Ends the last line of a file without a final LF; only a line with a kept byte (or a too long one) counts.
bool LineReader::finish()
{
  if (len_ == 0 && !too_long_)
  {
    return false;
  }
  close_line();
  return true;
}

} // namespace grenton::static_script
