// Content check of user.lua (user_script.h): a byte state machine over Lua blanks, `;` and comments.

#include "user_script.h"

namespace grenton::static_script
{
namespace
{

// Lua blank (lisspace of the Lua 5.3 lexer).
bool is_blank(char c)
{
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

} // namespace

// Outside comments: blanks and `;` pass, '-' may open a comment, anything else is a statement.
void UserScriptScanner::code_byte(char c)
{
  if (is_blank(c) || c == ';')
  {
    return;
  }
  if (c == '-')
  {
    state_ = State::Dash;
    return;
  }
  content_ = true;
}

// After "--": '[' may open a long comment, LF ends an empty short comment, anything else is a short comment.
void UserScriptScanner::comment_start_byte(char c)
{
  if (c == '[')
  {
    level_ = 0;
    state_ = State::LongOpen;
    return;
  }
  state_ = c == '\n' ? State::Code : State::Short;
}

// After "--[" and `level_` '=': another '=' or the second '[' of the long bracket; anything else makes it a short
// comment (`--[x` or `--[=x`).
void UserScriptScanner::long_open_byte(char c)
{
  if (c == '=')
  {
    if (level_ < 0xFFFFu)
    {
      ++level_;
    }
    return;
  }
  if (c == '[')
  {
    state_ = State::Long;
    return;
  }
  state_ = c == '\n' ? State::Code : State::Short;
}

// Inside a long comment after ']' and `closing_` '=': a ']' with as many '=' as the opening closes it; a ']' with
// another count may itself start the closing bracket.
void UserScriptScanner::long_close_byte(char c)
{
  if (c == '=')
  {
    if (closing_ < 0xFFFFu)
    {
      ++closing_;
    }
    return;
  }
  if (c == ']')
  {
    if (closing_ == level_)
    {
      state_ = State::Code;
      return;
    }
    closing_ = 0;
    return;
  }
  state_ = State::Long;
}

// One byte of the file.
void UserScriptScanner::byte(char c)
{
  switch (state_)
  {
  case State::Code:
    code_byte(c);
    break;
  case State::Dash:
    // A lone '-' is an operator (code); the byte after it is code as well.
    if (c == '-')
    {
      state_ = State::CommentStart;
      return;
    }
    content_ = true;
    state_ = State::Code;
    break;
  case State::CommentStart:
    comment_start_byte(c);
    break;
  case State::LongOpen:
    long_open_byte(c);
    break;
  case State::Short:
    state_ = c == '\n' ? State::Code : State::Short;
    break;
  case State::Long:
    if (c == ']')
    {
      closing_ = 0;
      state_ = State::LongClose;
    }
    break;
  case State::LongClose:
    long_close_byte(c);
    break;
  }
}

// Takes the bytes of `chunk`; stops looking once a statement was seen.
void UserScriptScanner::feed(std::string_view chunk)
{
  for (const char c : chunk)
  {
    if (content_)
    {
      return;
    }
    byte(c);
  }
}

// A lone '-' at the end is code; a long comment left open is a Lua error on the CLU, so it counts as content.
bool UserScriptScanner::finish()
{
  if (state_ == State::Dash || state_ == State::Long || state_ == State::LongClose)
  {
    content_ = true;
  }
  return content_;
}

} // namespace grenton::static_script
