// Command layer of the port 24 service shell (see shell_commands.h): parser, dispatch, `?` and `help` with the
// texts of the MQX Shell in the CLU 5.13.02 dump, and the command table of the production CLU.  Pure logic, tested
// natively (test_telnet_shell).

#include "shell_commands.h"

#include "shell_bus_commands.h"
#include "shell_file_commands.h"
#include "shell_file_write_commands.h"
#include "shell_info_commands.h"
#include "shell_system_commands.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace telnetshell
{
namespace
{

// isgraph() of the C locale without locale tables: printable characters except the space.
bool is_graph(char c)
{
  const auto u = static_cast<unsigned char>(c);
  return u > 0x20 && u < 0x7f;
}

// Lowers ASCII letters of `s` in place (_io_strtolower 0xdda6e).
void to_lower(char *s)
{
  for (; *s != '\0'; ++s)
  {
    if (*s >= 'A' && *s <= 'Z')
    {
      *s = static_cast<char>(*s - 'A' + 'a');
    }
  }
}

// Writes the parts of `parts` one after another.
void put_all(const Output &out, std::initializer_list<std::string_view> parts)
{
  for (const std::string_view p : parts)
  {
    out.put(p);
  }
}

// `?` (Shell_command_list): with one word lists the names "%-8s " with a line break after every eighth and after
// an unfinished last row; any other call prints the usage ("%s\n" short, "Usage: %s\n" full).
void cmd_list(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  const bool usage = help_request(argc, argv, short_help) || argc != 1;
  if (usage)
  {
    put_all(ctx.out, {short_help ? "" : "Usage: ", argv[0], "\n"});
    return;
  }
  int i = 0;
  for (const Command *c = ctx.table; c->name != nullptr; ++c, ++i)
  {
    char cell[32];
    std::snprintf(cell, sizeof cell, "%-8s ", c->name);
    ctx.out.put(cell);
    if ((i & 7) == 7)
    {
      ctx.out.put("\n");
    }
  }
  if ((i & 7) != 0)
  {
    ctx.out.put("\n");
  }
}

// `help <command>` (Shell_help, argc == 2): the CLU writes the command name, "help" and "usage" into the same
// ARGV array it got, so argv[1] is "help" afterwards and the error for an unknown name prints "help".
void help_one(Context &ctx, const char **argv)
{
  argv[0] = argv[1];
  argv[1] = "help";
  argv[2] = "usage";
  argv[3] = nullptr;
  for (const Command *c = ctx.table; c->name != nullptr; ++c)
  {
    if (std::strcmp(argv[0], c->name) == 0)
    {
      c->fn(ctx, 3, argv);
      return;
    }
  }
  put_all(ctx.out, {"Error, command \"", argv[1], "\" not registered.\n"});
}

// `help` (Shell_help): one word lists "Available commands:" and the short help of every command after three
// spaces; two words give the usage of that command; a help request or more words print the usage of `help`.
void cmd_help(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  bool usage = help_request(argc, argv, short_help);
  if (!usage && argc == 1)
  {
    ctx.out.put("Available commands:\n");
    for (const Command *c = ctx.table; c->name != nullptr; ++c)
    {
      argv[0] = c->name;
      argv[1] = "help";
      argv[2] = "short";
      argv[3] = nullptr;
      ctx.out.put("   ");
      c->fn(ctx, 3, argv);
    }
    return;
  }
  if (!usage && argc == 2)
  {
    help_one(ctx, argv);
    return;
  }
  usage = true;
  if (short_help)
  {
    put_all(ctx.out, {argv[0], " [<command>]\n"});
    return;
  }
  put_all(ctx.out, {"Usage: ", argv[0], " [<command>]\n", "   <command> = command to get help on\n"});
}

// Order of `?` on the production CLU (F-100); `version` and `ver` share one handler as in Shell_commands.
constexpr Command kCommands[] = {
    {"?", cmd_list},
    {"help", cmd_help},
    {"ipconfig", cmd_ipconfig},
    {"netstat", cmd_netstat},
    {"sendto", cmd_sendto},
    {"tftpd", cmd_tftpd},
    {"cd", cmd_cd},
    {"copy", cmd_copy},
    {"del", cmd_del},
    {"dir", cmd_dir},
    {"format", cmd_format},
    {"mkdir", cmd_mkdir},
    {"read", cmd_read},
    {"ren", cmd_ren},
    {"rmdir", cmd_rmdir},
    {"boot", cmd_boot},
    {"cls", cmd_cls},
    {"reset", cmd_reset},
    {"version", cmd_version},
    {"ver", cmd_version},
    {"mem", cmd_mem},
    {"hexdump", cmd_hexdump},
    {"mount", cmd_mount},
    {"lsmod", cmd_lsmod},
    {"testcr", cmd_testcr},
    {"set_key", cmd_set_key},
    {"setsn", cmd_setsn},
    {"getsn", cmd_getsn},
    {"test", cmd_test},
    {"gen_cert", cmd_gen_cert},
    {"update", cmd_update},
    {"tfbus_ver", cmd_tfbus_ver},
    {"msg_debug", cmd_msg_debug},
    {"stat_debug", cmd_stat_debug},
    {"diagnostic_pack", cmd_diagnostic_pack},
    {"force_ask", cmd_force_ask},
    {"reset_tfbus", cmd_reset_tfbus},
    {"killme", cmd_killme},
    {"zwls", cmd_zwls},
    {"zw_suc", cmd_zw_suc},
    {"zw_replicate", cmd_zw_replicate},
    {"zw_replicate_stop", cmd_zw_replicate_stop},
    {"zwrm", cmd_zwrm},
    {"zw_route", cmd_zw_route},
    {"zws", cmd_zws},
    {"restore_nvm", cmd_restore_nvm},
    {nullptr, nullptr},
};

} // namespace

// Short help (`short_fmt` with `name`) or the fixed usage text; see shell_commands.h.
void put_help(const Output &out, bool short_help, const char *short_fmt, const char *name, const char *usage)
{
  if (short_help)
  {
    print(out, short_fmt, name);
    return;
  }
  out.put(usage);
}

// Shell_check_help_request (dump:268749): exactly three words with "help" second.
bool help_request(int argc, const char **argv, bool &short_help)
{
  if (argc == 3 && std::strcmp(argv[1], "help") == 0)
  {
    short_help = std::strcmp(argv[2], "short") == 0;
    return true;
  }
  return false;
}

// Digits only, accumulated modulo 2^32 like the CLU.
bool parse_uint32(const char *arg, std::uint32_t &out)
{
  std::uint32_t v = 0;
  const char *p = arg;
  while (*p >= '0' && *p <= '9')
  {
    v = v * 10u + static_cast<std::uint32_t>(*p - '0');
    ++p;
  }
  if (*p != '\0')
  {
    return false;
  }
  out = v;
  return true;
}

// Sign then digits; the magnitude wraps like the CLU int_32 arithmetic.
bool parse_int32(const char *arg, std::int32_t &out)
{
  const bool negative = arg[0] == '-';
  std::uint32_t v = 0;
  if (!parse_uint32(negative ? arg + 1 : arg, v))
  {
    return false;
  }
  out = static_cast<std::int32_t>(negative ? 0u - v : v);
  return true;
}

// atoi: skips white space, takes a sign and the digits; the value wraps like the 32-bit int of the CLU.
std::int32_t atoi32(const char *arg)
{
  const char *p = arg;
  while (*p == ' ' || (*p >= '\t' && *p <= '\r'))
  {
    ++p;
  }
  const bool negative = *p == '-';
  if (*p == '-' || *p == '+')
  {
    ++p;
  }
  std::uint32_t v = 0;
  while (*p >= '0' && *p <= '9')
  {
    v = v * 10u + static_cast<std::uint32_t>(*p - '0');
    ++p;
  }
  return static_cast<std::int32_t>(negative ? 0u - v : v);
}

// Formats into a stack buffer of 256 bytes and writes the result.
void print(const Output &out, const char *fmt, ...)
{
  char buf[256];
  va_list ap;
  va_start(ap, fmt);
  const int n = std::vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  if (n <= 0)
  {
    return;
  }
  const std::size_t len = static_cast<std::size_t>(n) < sizeof buf ? static_cast<std::size_t>(n) : sizeof buf - 1;
  out.put(std::string_view(buf, len));
}

// The command table (see the header).
const Command *commands()
{
  return kCommands;
}

// Shell_parse_command_line (dump:268529): skips non-graph characters, takes a run of graph characters as a word
// and ends it with NUL; stops after kMaxArgs words or at the end of the line.
int tokenize(char *line, char **argv)
{
  int argc = 0;
  char *p = line;
  while (argc < kMaxArgs)
  {
    while (*p != '\0' && !is_graph(*p))
    {
      ++p;
    }
    if (*p == '\0')
    {
      break;
    }
    argv[argc++] = p;
    while (*p != '\0' && is_graph(*p))
    {
      ++p;
    }
    if (*p != '\0')
    {
      *p++ = '\0';
    }
  }
  return argc;
}

// Shell 0xdda60..0xddaaa: parse, lower the name, run the first command with that name or print kInvalidText.
void dispatch(Context &ctx, char *line)
{
  char *words[kMaxArgs] = {};
  const int argc = tokenize(line, words);
  if (argc <= 0)
  {
    return;
  }
  to_lower(words[0]);
  for (int i = 0; i <= kMaxArgs; ++i)
  {
    ctx.argv[i] = i < argc ? words[i] : nullptr;
  }
  for (const Command *c = ctx.table; c->name != nullptr; ++c)
  {
    if (std::strcmp(ctx.argv[0], c->name) == 0)
    {
      c->fn(ctx, argc, ctx.argv);
      return;
    }
  }
  ctx.out.put(kInvalidText);
}

} // namespace telnetshell
