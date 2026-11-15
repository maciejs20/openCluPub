// Session of the port 24 service shell (see shell_session.h): login, password, command loop and line editing of
// the CLU Shell, and the steps of streaming commands.  Pure logic, tested
// natively (test_telnet_shell).

#include "shell_session.h"

#include <cstring>

namespace telnetshell
{
namespace
{

constexpr std::uint8_t kBackspace = 8;

} // namespace

// Constant-time comparison: every byte of `b` is visited, a byte past the end of `a` compares with 0, and the
// length difference is folded into the result.
bool equal_ct(std::string_view a, std::string_view b)
{
  unsigned diff = a.size() == b.size() ? 0u : 1u;
  for (std::size_t i = 0; i < b.size(); ++i)
  {
    const auto x = i < a.size() ? static_cast<unsigned char>(a[i]) : 0u;
    diff |= x ^ static_cast<unsigned char>(b[i]);
  }
  return diff == 0;
}

// Resets the session and prints "Login:" (Shell 0xdd860: CMD_LINE starts empty, so the first check fails).
void Session::open(const Credentials &creds, Output out)
{
  clear_secrets();
  creds_ = creds;
  job_abort(ctx_);
  ctx_ = Context{};
  ctx_.out = out;
  ctx_.table = commands();
  ctx_.data = data_;
  ctx_.mfs = shared_mfs_ != nullptr ? shared_mfs_ : &mfs_;
  stage_ = Stage::Login;
  prompt();
}

// _io_fgetline 0xd21b0..0xd21f4: backspace removes the last character (ignored on an empty line); the character
// after 79 stored ones ends the line and starts the next one.
void Session::on_char(std::uint8_t c)
{
  if (closed())
  {
    return;
  }
  if (c == kBackspace)
  {
    if (len_ > 0)
    {
      len_ -= 1;
    }
    return;
  }
  if (len_ >= kLineMax)
  {
    submit();
    if (closed())
    {
      return;
    }
  }
  line_[len_++] = static_cast<char>(c);
}

// CR or LF ends the line.
void Session::on_line_end()
{
  if (!closed())
  {
    submit();
  }
}

// A failed read (fgets returns the partial line or NULL): a partial line is handled as a line, an empty one ends
// the shell like the CLU end of input.
void Session::on_read_failed()
{
  if (closed())
  {
    return;
  }
  if (len_ > 0)
  {
    submit();
    return;
  }
  end_failed_read();
}

// True while the job of the last command runs.
bool Session::busy() const
{
  return stage_ == Stage::Shell && job_active(ctx_);
}

// One job step; the prompt follows the last one (the CLU prints it after the command returns).
void Session::pump()
{
  if (!busy())
  {
    return;
  }
  job_step(ctx_);
  if (!job_active(ctx_))
  {
    prompt();
  }
}

// Closes the session without output and wipes what it held; a running job ends and closes its file.
void Session::close()
{
  job_abort(ctx_);
  stage_ = Stage::Closed;
  clear_secrets();
}

// Hands the finished line to the current stage and starts an empty one.
void Session::submit()
{
  line_[len_] = '\0';
  switch (stage_)
  {
  case Stage::Login:
    login_line();
    break;
  case Stage::Password:
    password_line();
    break;
  case Stage::Shell:
    run_line();
    break;
  case Stage::Closed:
    break;
  }
  len_ = 0;
  line_[0] = '\0';
}

// Login stage (Shell 0xdd84c..0xdd8dc): the right login goes to the password stage, whose first check runs on this
// same line (0xdd91a); a wrong one asks again, without a limit (F-101).
void Session::login_line()
{
  if (!creds_.configured() || !equal_ct(line_, creds_.login))
  {
    prompt();
    return;
  }
  stage_ = Stage::Password;
  if (equal_ct(line_, creds_.password))
  {
    accept_login();
    return;
  }
  prompt();
}

// Password stage (Shell 0xdd902..0xdd98c): the right password logs in, a wrong one asks for the password again,
// without a limit (F-101).
void Session::password_line()
{
  if (!creds_.configured() || !equal_ct(line_, creds_.password))
  {
    prompt();
    return;
  }
  accept_login();
}

// Login accepted (Shell 0xdd98e..0xdd9ea): "\n", "\n"; the line still in CMD_LINE (the password, or the
// login when it equals the password) then runs once as a command line and becomes the previous line, so "!" repeats
// it, like the CLU (F-96).
void Session::accept_login()
{
  stage_ = Stage::Shell;
  ctx_.out.put("\n");
  ctx_.out.put("\n");
  run_line();
}

// One pass of the command loop (Shell 0xdd9dc..0xddac0): '#' lines are skipped; "!" and 0xE0 'H' take the
// previous line, any other line becomes the previous line; then dispatch, and the prompt unless the command streams
// its output (pump() prints it at the end).
void Session::run_line()
{
  if (line_[0] != '\0' && line_[0] != '#')
  {
    if (std::strcmp(line_, "!") == 0 || std::strcmp(line_, "\xe0H") == 0)
    {
      std::memcpy(line_, history_, sizeof line_);
    }
    else
    {
      std::memcpy(history_, line_, sizeof history_);
    }
    dispatch(ctx_, line_);
  }
  if (job_active(ctx_))
  {
    return;
  }
  prompt();
}

// Prompt of the current stage; the shell prompt is "%s%s> " of the current device and directory.
void Session::prompt()
{
  switch (stage_)
  {
  case Stage::Login:
    ctx_.out.put(kLoginPrompt);
    break;
  case Stage::Password:
    ctx_.out.put(kPasswordPrompt);
    break;
  case Stage::Shell:
    ctx_.out.put(ctx_.loc.device);
    ctx_.out.put(ctx_.loc.dir);
    ctx_.out.put("> ");
    break;
  case Stage::Closed:
    break;
  }
}

// End of input (fgets NULL): "\n" at the read; before login the password stage is skipped and "\n" "\n" follow
// (0xdd98e, 0xdd9c2); then "Terminating shell.\n" (0xddb36).
void Session::end_failed_read()
{
  ctx_.out.put("\n");
  if (stage_ != Stage::Shell)
  {
    ctx_.out.put("\n\n");
  }
  ctx_.out.put(kTerminateText);
  stage_ = Stage::Closed;
  clear_secrets();
}

// Wipes the line, the previous line and the credential views.
void Session::clear_secrets()
{
  std::memset(line_, 0, sizeof line_);
  std::memset(history_, 0, sizeof history_);
  len_ = 0;
  creds_ = Credentials{};
}

} // namespace telnetshell
