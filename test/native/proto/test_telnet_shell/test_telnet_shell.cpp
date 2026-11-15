// Native tests of the port 24 service shell (lib/proto/telnet_shell): parser, dispatch, `?` and `help` with the command
// table of the production CLU, byte for byte against the session the operator captured on 2026-10-13 (F-100; the
// commands themselves are tested in test_telnet_shell_cmds), `exit` as an unknown command, the
// login/password flow of the CLU Shell, line editing, the failed-login lockout and the refusal without configured
// credentials.  The credentials are the made-up test pair "admin" / "pw" passed as parameters.
// Run: bash .claude/skills/openclu-coding/test.sh test_telnet_shell

#include <unity.h>

#include "shell_commands.h"
#include "shell_session.h"

#include <cstring>
#include <string>

namespace
{

const telnetshell::Credentials kCreds{"admin", "pw"};

std::string g_out;

// `?` of the 46 commands: "%-8s " per name, a line break after every eighth and after the last row.
constexpr const char *kList = "?        help     ipconfig netstat  sendto   tftpd    cd       copy     \n"
                              "del      dir      format   mkdir    read     ren      rmdir    boot     \n"
                              "cls      reset    version  ver      mem      hexdump  mount    lsmod    \n"
                              "testcr   set_key  setsn    getsn    test     gen_cert update   tfbus_ver \n"
                              "msg_debug stat_debug diagnostic_pack force_ask reset_tfbus killme   zwls     zw_suc   \n"
                              "zw_replicate zw_replicate_stop zwrm     zw_route zws      restore_nvm \n";

// `help`: the short help of every command after three spaces, with the CLU quirks: "reg" for version and ver, the
// empty printf("%s\n") of gen_cert, the extra ']' of dir and nothing at all for restore_nvm (its "   " stays
// before the prompt).  The trailing spaces are those of the "%s \n" formats of the dump.
constexpr const char *kHelpList = "Available commands:\n"
                                  "   ?\n"
                                  "   help [<command>]\n"
                                  "   ipconfig [<device>] [<command>]\n"
                                  "   netstat\n"
                                  "   sendto <host> <port> [<length>] [<count>]\n"
                                  "   tftpd [start|stop]\n"
                                  "   cd <directory> \n"
                                  "   copy <source> <dest> \n"
                                  "   del <file> \n"
                                  "   dir [<filespec>] [<attr>]]\n"
                                  "   format <drive:> [<volume label>]\n"
                                  "   mkdir <directory> \n"
                                  "   read <filename> <bytes> [<seek_mode>] [<offset>]\n"
                                  "   ren <oldname> <newname> \n"
                                  "   rmdir <directory> \n"
                                  "   boot \n"
                                  "   cls \n"
                                  "   reset \n"
                                  "   reg\n"
                                  "   reg\n"
                                  "   mem\n"
                                  "   hexdump <file>\n"
                                  "   mount \n"
                                  "   lsmod\n"
                                  "   testcr \n"
                                  "   set_key \n"
                                  "   setsn \n"
                                  "   getsn \n"
                                  "   test \n"
                                  "   \n"
                                  "   update [Typ modulu]\n"
                                  "   tfbus_ver\n"
                                  "   msg_debug [on/off]\n"
                                  "   stat_debug [on/off]\n"
                                  "   diagnostic_pack\n"
                                  "   force_ask [LN modulu]\n"
                                  "   reset_tfbus [LN modulu]\n"
                                  "   killme <command>\n"
                                  "   zwls\n"
                                  "   zw_suc\n"
                                  "   zw_replicate\n"
                                  "   zw_replicate_stop\n"
                                  "   zwrm NODE_ID\n"
                                  "   zw_route NODE_ID REPETER0 REPETER1 REPETER2 REPETER3 SPEED \n"
                                  "   zws NODE_ID TIMEOUT DATA\n"
                                  "   ";

// The capture of the production CLU (build/telnet24-real-clu.txt, 2026-10-13) between "a:\> ?" and the next prompt,
// and between "a:\> help" and "a:\> ipconfig".  The capture lost the trailing spaces of every line.
constexpr const char *kCaptureList =
    "?        help     ipconfig netstat  sendto   tftpd    cd       copy\n"
    "del      dir      format   mkdir    read     ren      rmdir    boot\n"
    "cls      reset    version  ver      mem      hexdump  mount    lsmod\n"
    "testcr   set_key  setsn    getsn    test     gen_cert update   tfbus_ver\n"
    "msg_debug stat_debug diagnostic_pack force_ask reset_tfbus killme   zwls     zw_suc\n"
    "zw_replicate zw_replicate_stop zwrm     zw_route zws      restore_nvm\n";
constexpr const char *kCaptureHelp = "Available commands:\n"
                                     "   ?\n"
                                     "   help [<command>]\n"
                                     "   ipconfig [<device>] [<command>]\n"
                                     "   netstat\n"
                                     "   sendto <host> <port> [<length>] [<count>]\n"
                                     "   tftpd [start|stop]\n"
                                     "   cd <directory>\n"
                                     "   copy <source> <dest>\n"
                                     "   del <file>\n"
                                     "   dir [<filespec>] [<attr>]]\n"
                                     "   format <drive:> [<volume label>]\n"
                                     "   mkdir <directory>\n"
                                     "   read <filename> <bytes> [<seek_mode>] [<offset>]\n"
                                     "   ren <oldname> <newname>\n"
                                     "   rmdir <directory>\n"
                                     "   boot\n"
                                     "   cls\n"
                                     "   reset\n"
                                     "   reg\n"
                                     "   reg\n"
                                     "   mem\n"
                                     "   hexdump <file>\n"
                                     "   mount\n"
                                     "   lsmod\n"
                                     "   testcr\n"
                                     "   set_key\n"
                                     "   setsn\n"
                                     "   getsn\n"
                                     "   test\n"
                                     "\n"
                                     "   update [Typ modulu]\n"
                                     "   tfbus_ver\n"
                                     "   msg_debug [on/off]\n"
                                     "   stat_debug [on/off]\n"
                                     "   diagnostic_pack\n"
                                     "   force_ask [LN modulu]\n"
                                     "   reset_tfbus [LN modulu]\n"
                                     "   killme <command>\n"
                                     "   zwls\n"
                                     "   zw_suc\n"
                                     "   zw_replicate\n"
                                     "   zw_replicate_stop\n"
                                     "   zwrm NODE_ID\n"
                                     "   zw_route NODE_ID REPETER0 REPETER1 REPETER2 REPETER3 SPEED\n"
                                     "   zws NODE_ID TIMEOUT DATA\n"
                                     "   ";

// Removes the spaces before every line end (what the capture lost); the text after the last line end stays.
std::string strip_trailing(const std::string &text)
{
  std::string out;
  std::size_t start = 0;
  for (std::size_t nl = text.find('\n'); nl != std::string::npos; nl = text.find('\n', start))
  {
    std::string line = text.substr(start, nl - start);
    while (!line.empty() && line.back() == ' ')
    {
      line.pop_back();
    }
    out += line + "\n";
    start = nl + 1;
  }
  return out + text.substr(start);
}

// Output writer of the tests: appends to g_out.
void collect(void *, std::string_view text)
{
  g_out.append(text);
}

const telnetshell::Output kOut{collect, nullptr};

// Feeds `text` as delivered characters; '\n' ends a line.
void type(telnetshell::Session &s, const std::string &text)
{
  for (const char c : text)
  {
    if (c == '\n')
    {
      s.on_line_end();
    }
    else
    {
      s.on_char(static_cast<std::uint8_t>(c));
    }
  }
}

// Runs one command line through dispatch() with the part 1 table; returns the output.
std::string run(const char *line)
{
  g_out.clear();
  telnetshell::Context ctx{};
  ctx.out = kOut;
  ctx.table = telnetshell::commands();
  char buf[telnetshell::kLineMax + 1];
  std::strncpy(buf, line, sizeof buf - 1);
  buf[sizeof buf - 1] = '\0';
  telnetshell::dispatch(ctx, buf);
  return g_out;
}

// Opens a session and logs in with the test pair; g_out is cleared afterwards.
void login(telnetshell::Session &s)
{
  s.open(kCreds, kOut);
  type(s, "admin\npw\n");
  g_out.clear();
}

} // namespace

// Before each test: empty output.
void setUp()
{
  g_out.clear();
}

// After each test: nothing to release.
void tearDown() {}

// Words are runs of graph characters; spaces, tabs and other control characters separate them.
void test_tokenize_splits_on_non_graph()
{
  char line[] = "  help \t dir\x01x  ";
  char *argv[telnetshell::kMaxArgs] = {};
  TEST_ASSERT_EQUAL_INT(3, telnetshell::tokenize(line, argv));
  TEST_ASSERT_EQUAL_STRING("help", argv[0]);
  TEST_ASSERT_EQUAL_STRING("dir", argv[1]);
  TEST_ASSERT_EQUAL_STRING("x", argv[2]);
}

// An empty or blank line has no words.
void test_tokenize_blank_line()
{
  char line[] = "   ";
  char *argv[telnetshell::kMaxArgs] = {};
  TEST_ASSERT_EQUAL_INT(0, telnetshell::tokenize(line, argv));
}

// At most kMaxArgs words are parsed; the ninth is left out.
void test_tokenize_limit()
{
  char line[] = "a b c d e f g h i";
  char *argv[telnetshell::kMaxArgs] = {};
  TEST_ASSERT_EQUAL_INT(8, telnetshell::tokenize(line, argv));
  TEST_ASSERT_EQUAL_STRING("h", argv[7]);
}

// An unknown name prints the CLU text.
void test_dispatch_unknown_command()
{
  TEST_ASSERT_EQUAL_STRING("Invalid command.  Type 'help' for a list of commands.\n", run("frobnicate").c_str());
}

// The command name is lowered before the lookup.
void test_dispatch_lowers_name()
{
  TEST_ASSERT_EQUAL_STRING("Usage: help [<command>]\n   <command> = command to get help on\n",
                           run("HELP help").c_str());
}

// A blank line runs nothing.
void test_dispatch_blank_line()
{
  TEST_ASSERT_EQUAL_STRING("", run("  ").c_str());
}

// `help` lists every command with its short help after three spaces.
void test_help_lists_commands()
{
  TEST_ASSERT_EQUAL_STRING(kHelpList, run("help").c_str());
}

// `help <command>` prints the full usage of that command.
void test_help_of_command()
{
  TEST_ASSERT_EQUAL_STRING("Usage: ?\n", run("help ?").c_str());
  TEST_ASSERT_EQUAL_STRING("Usage: resets CPU\n", run("help reset").c_str());
}

// `help <unknown>`: the CLU error names "help" because the ARGV array was rewritten.  `exit` is not a CLU command.
void test_help_unknown_command()
{
  TEST_ASSERT_EQUAL_STRING("Error, command \"help\" not registered.\n", run("help exit").c_str());
}

// `help a b` (three words, not a help request) prints the usage of help with the first word.
void test_help_too_many_words()
{
  TEST_ASSERT_EQUAL_STRING("Usage: help [<command>]\n   <command> = command to get help on\n",
                           run("help a b").c_str());
}

// `help help short` prints the short help of help.
void test_help_short_request()
{
  TEST_ASSERT_EQUAL_STRING("help [<command>]\n", run("help help short").c_str());
}

// `?` lists the names "%-8s " and ends the unfinished row.
void test_list_command()
{
  TEST_ASSERT_EQUAL_STRING(kList, run("?").c_str());
}

// `? x` prints the usage of `?`.
void test_list_usage()
{
  TEST_ASSERT_EQUAL_STRING("Usage: ?\n", run("? x").c_str());
}

// `exit` is not in the CLU table: "Invalid command." like on the production CLU (F-100), with or without a word.
void test_exit_is_invalid()
{
  TEST_ASSERT_EQUAL_STRING("Invalid command.  Type 'help' for a list of commands.\n", run("exit").c_str());
  TEST_ASSERT_EQUAL_STRING("Invalid command.  Type 'help' for a list of commands.\n", run("exit now").c_str());
}

// `?` and `help` equal the capture of the production CLU once the trailing spaces it lost are removed.
void test_list_and_help_match_capture()
{
  TEST_ASSERT_EQUAL_STRING(kCaptureList, strip_trailing(run("?")).c_str());
  TEST_ASSERT_EQUAL_STRING(kCaptureHelp, strip_trailing(run("help")).c_str());
}

// The `help` list is the longest one-call output; it fits kSyncOutputMax, which the server reserves before input.
void test_help_fits_sync_output()
{
  TEST_ASSERT_TRUE(run("help").size() <= telnetshell::kSyncOutputMax);
}

// Every command of the table is accepted: none answers "Invalid command." for its name alone or a help request.
void test_every_command_accepted()
{
  for (const telnetshell::Command *c = telnetshell::commands(); c->name != nullptr; ++c)
  {
    if (std::strcmp(c->name, "reset") == 0 || std::strcmp(c->name, "killme") == 0)
    {
      continue;
    }
    std::string line = std::string(c->name) + " help short";
    TEST_ASSERT_TRUE_MESSAGE(run(line.c_str()).find("Invalid command") == std::string::npos, c->name);
    TEST_ASSERT_TRUE_MESSAGE(run(c->name).find("Invalid command") == std::string::npos, c->name);
  }
}

// Constant-time comparison: equal, different, prefix, longer and empty values.
void test_equal_ct()
{
  TEST_ASSERT_TRUE(telnetshell::equal_ct("pw", "pw"));
  TEST_ASSERT_FALSE(telnetshell::equal_ct("pX", "pw"));
  TEST_ASSERT_FALSE(telnetshell::equal_ct("p", "pw"));
  TEST_ASSERT_FALSE(telnetshell::equal_ct("pww", "pw"));
  TEST_ASSERT_FALSE(telnetshell::equal_ct("", "pw"));
  TEST_ASSERT_TRUE(telnetshell::equal_ct("", ""));
}

// The session opens with "Login:".
void test_session_opens_with_login_prompt()
{
  telnetshell::Session s;
  s.open(kCreds, kOut);
  TEST_ASSERT_EQUAL_STRING("Login:", g_out.c_str());
  TEST_ASSERT_TRUE(s.stage() == telnetshell::Stage::Login);
}

// Right login and password: "\nPassword:", then "\n\n", the password line runs once as a command line ("Invalid
// command.", as in the capture of the production CLU) and the shell prompt follows; "!" repeats that line, because
// it is the previous line (F-96).  The password itself is not in the output.
void test_session_right_login()
{
  telnetshell::Session s;
  s.open(kCreds, kOut);
  type(s, "admin\n");
  TEST_ASSERT_EQUAL_STRING("Login:\nPassword:", g_out.c_str());
  type(s, "pw\n");
  TEST_ASSERT_EQUAL_STRING("Login:\nPassword:\n\nInvalid command.  Type 'help' for a list of commands.\na:\\> ",
                           g_out.c_str());
  TEST_ASSERT_TRUE(s.stage() == telnetshell::Stage::Shell);
  g_out.clear();
  type(s, "!\n");
  TEST_ASSERT_EQUAL_STRING("Invalid command.  Type 'help' for a list of commands.\na:\\> ", g_out.c_str());
  TEST_ASSERT_TRUE(g_out.find("pw") == std::string::npos);
}

// A wrong login prints "Login:" again.
void test_session_wrong_login()
{
  telnetshell::Session s;
  s.open(kCreds, kOut);
  type(s, "root\n");
  TEST_ASSERT_EQUAL_STRING("Login:Login:", g_out.c_str());
  TEST_ASSERT_TRUE(s.stage() == telnetshell::Stage::Login);
}

// An empty login line is wrong too.
void test_session_empty_login_line()
{
  telnetshell::Session s;
  s.open(kCreds, kOut);
  type(s, "\n");
  TEST_ASSERT_EQUAL_STRING("Login:Login:", g_out.c_str());
}

// A wrong password asks for the password again (not the login); the right one then works.
void test_session_wrong_password_retries()
{
  telnetshell::Session s;
  s.open(kCreds, kOut);
  type(s, "admin\nxx\n");
  TEST_ASSERT_EQUAL_STRING("Login:\nPassword:\nPassword:", g_out.c_str());
  TEST_ASSERT_TRUE(s.stage() == telnetshell::Stage::Password);
  type(s, "pw\n");
  TEST_ASSERT_TRUE(s.stage() == telnetshell::Stage::Shell);
}

// A login equal to the password skips the password prompt (the first check runs on the login line), and that line
// runs as a command.
void test_session_login_equal_password()
{
  telnetshell::Session s;
  s.open(telnetshell::Credentials{"same", "same"}, kOut);
  type(s, "same\n");
  TEST_ASSERT_EQUAL_STRING("Login:\n\nInvalid command.  Type 'help' for a list of commands.\na:\\> ", g_out.c_str());
  TEST_ASSERT_TRUE(s.stage() == telnetshell::Stage::Shell);
}

// Without a configured login or password every login line is refused, also an empty one.
void test_session_unconfigured_refuses()
{
  telnetshell::Session s;
  s.open(telnetshell::Credentials{"", ""}, kOut);
  type(s, "\n\n");
  TEST_ASSERT_TRUE(s.stage() == telnetshell::Stage::Login);
  s.open(telnetshell::Credentials{"admin", ""}, kOut);
  type(s, "admin\n\n");
  TEST_ASSERT_TRUE(s.stage() != telnetshell::Stage::Shell);
  s.open(telnetshell::Credentials{"", "pw"}, kOut);
  type(s, "\npw\n");
  TEST_ASSERT_TRUE(s.stage() == telnetshell::Stage::Login);
}







// No login limit like the CLU (F-101): after 50 wrong logins and 50 wrong passwords every line still gets its prompt
// and the right pair logs in.
void test_session_no_login_limit()
{
  telnetshell::Session s;
  s.open(kCreds, kOut);
  std::string expect = "Login:";
  for (int i = 0; i < 50; ++i)
  {
    type(s, "root\n");
    expect += "Login:";
  }
  TEST_ASSERT_EQUAL_STRING(expect.c_str(), g_out.c_str());
  type(s, "admin\n");
  for (int i = 0; i < 50; ++i)
  {
    type(s, "bad\n");
  }
  TEST_ASSERT_TRUE(s.stage() == telnetshell::Stage::Password);
  g_out.clear();
  type(s, "pw\n");
  TEST_ASSERT_TRUE(s.stage() == telnetshell::Stage::Shell);
  TEST_ASSERT_EQUAL_STRING("\n\nInvalid command.  Type 'help' for a list of commands.\na:\\> ", g_out.c_str());
}

// Backspace removes the last character; on an empty line it is ignored.
void test_session_backspace_edits()
{
  telnetshell::Session s;
  s.open(kCreds, kOut);
  type(s, "\badmX\bin\n");
  TEST_ASSERT_TRUE(s.stage() == telnetshell::Stage::Password);
}

// The character after 79 stored ones ends the line and starts the next one.
void test_session_line_limit()
{
  telnetshell::Session s;
  login(s);
  type(s, std::string(79, 'x'));
  TEST_ASSERT_EQUAL_STRING("", g_out.c_str());
  type(s, "y");
  TEST_ASSERT_EQUAL_STRING("Invalid command.  Type 'help' for a list of commands.\na:\\> ", g_out.c_str());
  g_out.clear();
  type(s, "\n");
  TEST_ASSERT_EQUAL_STRING("Invalid command.  Type 'help' for a list of commands.\na:\\> ", g_out.c_str());
}

// In the shell: an empty line and a '#' line only print the prompt; a command prints its output and the prompt.
void test_session_shell_lines()
{
  telnetshell::Session s;
  login(s);
  type(s, "\n# note\n?\n");
  TEST_ASSERT_EQUAL_STRING((std::string("a:\\> a:\\> ") + kList + "a:\\> ").c_str(), g_out.c_str());
}

// "!" repeats the previous line.
void test_session_history()
{
  telnetshell::Session s;
  login(s);
  type(s, "help ?\n!\n");
  TEST_ASSERT_EQUAL_STRING("Usage: ?\na:\\> Usage: ?\na:\\> ", g_out.c_str());
}

// `exit` in a session: "Invalid command." and the prompt; the session stays open.
void test_session_exit_is_invalid()
{
  telnetshell::Session s;
  login(s);
  type(s, "EXIT\n");
  TEST_ASSERT_EQUAL_STRING("Invalid command.  Type 'help' for a list of commands.\na:\\> ", g_out.c_str());
  TEST_ASSERT_FALSE(s.closed());
}

// A failed read with an empty line ends the shell: in the shell "\n" + the closing text, before login "\n\n\n" +
// the closing text.
void test_session_read_failed_ends()
{
  telnetshell::Session s;
  login(s);
  s.on_read_failed();
  TEST_ASSERT_EQUAL_STRING("\nTerminating shell.\n", g_out.c_str());
  TEST_ASSERT_TRUE(s.closed());
  g_out.clear();
  s.open(kCreds, kOut);
  s.on_read_failed();
  TEST_ASSERT_EQUAL_STRING("Login:\n\n\nTerminating shell.\n", g_out.c_str());
}

// A failed read with a partial line handles the line.
void test_session_read_failed_partial_line()
{
  telnetshell::Session s;
  s.open(kCreds, kOut);
  type(s, "admin");
  s.on_read_failed();
  TEST_ASSERT_TRUE(s.stage() == telnetshell::Stage::Password);
}

// close() ends the session without output and ignores later input; a new login then works with a fresh line.
void test_session_close_wipes()
{
  telnetshell::Session s;
  login(s);
  type(s, "help ?\n");
  s.close();
  TEST_ASSERT_TRUE(s.closed());
  type(s, "help\n");
  TEST_ASSERT_EQUAL_STRING("Usage: ?\na:\\> ", g_out.c_str());
  login(s);
  type(s, "?\n!\n");
  TEST_ASSERT_EQUAL_STRING((std::string(kList) + "a:\\> " + kList + "a:\\> ").c_str(), g_out.c_str());
}

// Runs the tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_tokenize_splits_on_non_graph);
  RUN_TEST(test_tokenize_blank_line);
  RUN_TEST(test_tokenize_limit);
  RUN_TEST(test_dispatch_unknown_command);
  RUN_TEST(test_dispatch_lowers_name);
  RUN_TEST(test_dispatch_blank_line);
  RUN_TEST(test_help_lists_commands);
  RUN_TEST(test_help_of_command);
  RUN_TEST(test_help_unknown_command);
  RUN_TEST(test_help_too_many_words);
  RUN_TEST(test_help_short_request);
  RUN_TEST(test_list_command);
  RUN_TEST(test_list_usage);
  RUN_TEST(test_exit_is_invalid);
  RUN_TEST(test_list_and_help_match_capture);
  RUN_TEST(test_help_fits_sync_output);
  RUN_TEST(test_every_command_accepted);
  RUN_TEST(test_equal_ct);
  RUN_TEST(test_session_opens_with_login_prompt);
  RUN_TEST(test_session_right_login);
  RUN_TEST(test_session_wrong_login);
  RUN_TEST(test_session_empty_login_line);
  RUN_TEST(test_session_wrong_password_retries);
  RUN_TEST(test_session_login_equal_password);
  RUN_TEST(test_session_unconfigured_refuses);
  RUN_TEST(test_session_no_login_limit);
  RUN_TEST(test_session_backspace_edits);
  RUN_TEST(test_session_line_limit);
  RUN_TEST(test_session_shell_lines);
  RUN_TEST(test_session_history);
  RUN_TEST(test_session_exit_is_invalid);
  RUN_TEST(test_session_read_failed_ends);
  RUN_TEST(test_session_read_failed_partial_line);
  RUN_TEST(test_session_close_wipes);
  return UNITY_END();
}
