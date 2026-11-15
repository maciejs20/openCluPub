// Streaming parser of main.lua (main_parser.h): the fixed shape as a sequence of expected lines.

#include "main_parser.h"

#include <array>
#include <cstring>

namespace grenton::static_script
{
namespace
{

// The fixed lines in order; the checkAlive answer line (step kReturnStep) is read by its tokens.
constexpr std::array<std::string_view, 9> kShape = {
    "require \"user\"", "require \"om\"", "function checkAlive()", "", "end",
    "SYSTEM.Init()",    "repeat",         "SYSTEM.Loop()",         "until 1==2",
};
constexpr std::uint8_t kUserStep = 0;
constexpr std::uint8_t kOmStep = 1;
constexpr std::uint8_t kReturnStep = 3;
constexpr std::uint8_t kInitStep = 5;
constexpr std::uint8_t kRepeatStep = 6;
constexpr std::string_view kCollect = "collectgarbage(\"collect\")";

// collectgarbage may stand between top-level statements: not inside checkAlive() and not inside the loop.
bool collect_allowed(std::uint8_t step)
{
  return step <= kReturnStep - 1 || (step > kReturnStep + 1 && step <= kRepeatStep);
}

} // namespace

// Takes the next bytes; every complete line is handled at once.
void MainParser::feed(std::string_view chunk)
{
  while (reader_.next(chunk))
  {
    on_line();
  }
}

// Ends the file: the last line, then one Missing anomaly when a part of the shape was not read.
void MainParser::finish()
{
  if (reader_.finish())
  {
    on_line();
  }
  p_.main_complete = step_ == kShape.size();
  if (!p_.main_complete)
  {
    report(p_, File::Main, 0, AnomalyKind::Missing);
  }
}

// `return "<id>"`: keeps the id (at most kCheckAliveMax characters, NameTooLong above).
bool MainParser::read_check_alive()
{
  if (tokenize(reader_.data(), reader_.size(), tokens_) != LexResult::Ok || tokens_.count != 2 ||
      tokens_.tok[0].kind != Tok::Name || token_text(reader_.data(), tokens_.tok[0]) != "return" ||
      tokens_.tok[1].kind != Tok::String)
  {
    return false;
  }
  const std::string_view id = token_text(reader_.data(), tokens_.tok[1]);
  if (id.size() > kCheckAliveMax)
  {
    report(p_, File::Main, reader_.number(), AnomalyKind::NameTooLong);
    return true;
  }
  std::memcpy(p_.check_alive, id.data(), id.size());
  p_.check_alive[id.size()] = '\0';
  return true;
}

// One line: blank and comment lines pass; the next part of the shape advances; anything else is an anomaly.
void MainParser::on_line()
{
  const std::string_view line = reader_.text();
  if (reader_.too_long())
  {
    report(p_, File::Main, reader_.number(), AnomalyKind::LineTooLong);
    return;
  }
  if (line.empty() || line.starts_with("--"))
  {
    return;
  }
  if (line == kCollect && collect_allowed(step_))
  {
    return;
  }
  const bool expected = step_ < kShape.size() && (step_ == kReturnStep ? read_check_alive() : line == kShape[step_]);
  if (!expected)
  {
    report(p_, File::Main, reader_.number(), AnomalyKind::Unsupported);
    return;
  }
  if (step_ == kUserStep)
  {
    // A-101: user.lua is not run; whether that is an anomaly depends on its content (note_user_script()).
    p_.user_line = line16(reader_.number());
  }
  // The executor loads om.lua only after its require, and SYSTEM.Init starts the OnInit timing.
  p_.om_required = p_.om_required || step_ == kOmStep;
  p_.system_init = p_.system_init || step_ == kInitStep;
  ++step_;
}

} // namespace grenton::static_script
