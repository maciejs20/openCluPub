#pragma once

// Session of the port 24 service shell: the login and password loop and the command loop of the CLU `Shell`
// (SHELL_MODE_INPUT_OUTPUT, Telnetd_shell_fn 0xdd19a) and the line editing of `_io_fgetline`.  Pure logic with no
// sockets: the telnet server of the grenton task feeds it the characters the NVT layer delivers and sends the text it
// writes (every delivered character is echoed by the NVT layer, the password too, like the production CLU: operator
// observation 2026-10-13, F-101).  Grenton task only.
//
// CLU flow (docs/grenton.md F-95, F-96; Shell 0xdd83e..0xddb38):
//  - "Login:" until a line equals the login (a wrong or empty line prints "Login:" again, no limit);
//  - "\nPassword:" until a line equals the password; the first check runs on the login line still
//    in CMD_LINE, so a login equal to the password skips the prompt; a wrong password asks for the password again;
//  - "\n", "\n"; the password line is still in CMD_LINE and runs once as a command line (usually
//    "Invalid command..."), then the prompt "%s%s> " of the current device and directory ("a:\> " at the start)
//    after every line;
//  - a line starting with '#' is skipped, "!" (or 0xE0 'H') repeats the previous line, any other line becomes the
//    previous line;
//  - a failed read prints "\n" and ends the shell with "Terminating shell.\n" (the 5.13.02 table has no `exit`).
// There is no limit on failed lines and no idle timeout (like the CLU, F-101).
// Invariants: with an empty configured login or password every login line is wrong; the typed and configured
// passwords are compared in constant time and never written by the session (the NVT echo shows what is typed).
// While a command streams its output (shell_job.h) the session is busy: the server feeds no input and calls pump()
// until the job ends, then the prompt follows.

#include "shell_commands.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace telnetshell
{

// CMD_LINE of the CLU Shell holds 80 bytes; _io_fgetline keeps 79 characters (0xd219a).
constexpr std::size_t kLineMax = 79;

constexpr std::string_view kLoginPrompt = "Login:";
constexpr std::string_view kPasswordPrompt = "\nPassword:";
// "%s%s> " with the device "a:" and the directory "\" (Shell 0xddac0; prompt seen on the CLU, overview.md): the
// prompt of a new session.
constexpr std::string_view kShellPrompt = "a:\\> ";
// Longest shell prompt: the device, the directory and "> ".
constexpr std::size_t kPromptMax = kDeviceMax + kPathMax + 2;
constexpr std::string_view kTerminateText = "Terminating shell.\n";

// Login data of port 24: views of the operator's secrets (or of a test pair).  Both must be non-empty.
struct Credentials
{
  std::string_view login;
  std::string_view password;

  // True when both values are set; otherwise every login is refused.
  bool configured() const { return !login.empty() && !password.empty(); }
};

// Compares `a` and `b` in a time that depends only on the length of `b` (the configured value), not on where they
// differ; true when they are equal.
bool equal_ct(std::string_view a, std::string_view b);

// Stage of one session.
enum class Stage : std::uint8_t
{
  Login,
  Password,
  Shell,
  Closed
};

// One client session.  open() starts it; the server then calls on_char(), on_line_end() and on_read_failed() and
// closes the socket when closed() is true and the output was sent.
class Session
{
public:
  // Starts a session: prints "Login:".
  void open(const Credentials &creds, Output out);
  // Uses `dirs` (owned by the caller, it outlives the session) as the MFS current directories from the next open();
  // nullptr goes back to the session's own table.
  void share_mfs(MfsDirs *dirs)
  {
    shared_mfs_ = dirs;
  }
  // A character delivered by the NVT layer other than CR/LF (backspace edits the line).
  void on_char(std::uint8_t c);
  // CR or LF delivered by the NVT layer: the line is complete.
  void on_line_end();
  // The read failed (CR followed by another byte): a partial line counts as a line, an empty one ends the shell.
  void on_read_failed();
  // Data source and actions of the shell commands, kept across sessions (nullptr: they print nothing).
  void set_provider(Provider *data) { data_ = data; }
  // True while a command streams its output (no input is fed then).
  bool busy() const;
  // Runs one step of the streaming command; after its last step prints the prompt.
  void pump();
  // The connection ended outside the shell (disconnect, timeout): closed, line and previous line wiped.
  void close();

  Stage stage() const { return stage_; }
  bool closed() const { return stage_ == Stage::Closed; }

private:
  void submit();
  void login_line();
  void password_line();
  void accept_login();
  void run_line();
  void prompt();
  void end_failed_read();
  void clear_secrets();

  Credentials creds_{};
  Provider *data_ = nullptr;
  // MFS current directories of the volumes: they belong to the file system, so a new session keeps them; the
  // firmware shares the table of its file store (share_mfs), whose TFTP names use it too (P-43).
  MfsDirs mfs_{};
  MfsDirs *shared_mfs_ = nullptr;
  Context ctx_{};
  Stage stage_ = Stage::Closed;
  char line_[kLineMax + 1] = {};
  std::size_t len_ = 0;
  char history_[kLineMax + 1] = {};
};

} // namespace telnetshell
