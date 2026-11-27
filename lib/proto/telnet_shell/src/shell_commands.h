#pragma once

// Command layer of the port 24 service shell, after the MQX Shell of the CLU 5.13.02 dump: the line parser
// (Shell_parse_command_line), the command table, the dispatch with its "Invalid command" text, the `?` list
// (Shell_command_list) and `help` (Shell_help with Shell_check_help_request).  The commands live in
// shell_info_commands.h, shell_file_commands.h, shell_file_write_commands.h, shell_system_commands.h and
// shell_bus_commands.h.  Pure logic with no sockets; the session
// (shell_session.h) calls it for every accepted line.  Single-threaded: the grenton task owns the session.
//
// Sources (docs/non-free/clu-firmware/code/useful-source.c, recovered C of the dump):
//  - Shell_parse_command_line (dump:268529): words are runs of isgraph() characters, at most SHELL_MAX_ARGS;
//  - Shell_check_help_request (dump:268749): a help request is exactly three words with "help" second, short
//    when the third is "short";
//  - Shell_command_list (dump:455978): names "%-8s " with a line break after every eighth;
//  - Shell_help (dump:457252): "Available commands:" and the short help of every command after three spaces;
//    `help <command>` calls the command with "help usage" in the same ARGV array (so the error text names
//    "help", see help_one());
//  - Shell 0xddaaa: "Invalid command.  Type 'help' for a list of commands.\n"; 0xdda6e: the command name is
//    lowered before the lookup.

#include "shell_data.h"
#include "shell_job.h"
#include "shell_path.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace telnetshell
{

// Writes text to the client (the server encodes it through the NVT layer).  Called synchronously.
using WriteFn = void (*)(void *ctx, std::string_view text);

// Destination of the shell output.
struct Output
{
  WriteFn write = nullptr;
  void *ctx = nullptr;

  // Writes `text` when a writer is set.
  void put(std::string_view text) const
  {
    if (write != nullptr)
    {
      write(ctx, text);
    }
  }
};

// Words parsed from one line.  Hypothesis (Z-186): SHELL_MAX_ARGS of the CLU is the MQX default 8; words after the
// eighth are not parsed.
constexpr int kMaxArgs = 8;

// Most characters one command prints at once outside a job (before the NVT encoding, which at most doubles them):
// the `help` list of all 46 commands is the longest (test_help_fits_sync_output).  The server keeps room for it
// before it reads the next input byte.
constexpr std::size_t kSyncOutputMax = 1536;

// Text after an unknown command (Shell 0xddaaa).
constexpr std::string_view kInvalidText = "Invalid command.  Type 'help' for a list of commands.\n";

struct Command;

// State a command handler sees: output, command table, the shared ARGV array (Shell_help rewrites it like the
// CLU), the data source, the current device and directory, the MFS current directories, and the running job.
struct Context
{
  Output out{};
  const Command *table = nullptr;
  const char *argv[kMaxArgs + 1] = {};
  // Data source and actions of the shell commands; nullptr makes them print nothing.
  Provider *data = nullptr;
  Location loc{};
  // MFS current directory of each volume (owned by the session, it outlives one client); nullptr means the root.
  MfsDirs *mfs = nullptr;
  Job job{};
};

// printf into a 256-byte buffer and write it (longer text is cut); the commands print their CLU formats with it.
void print(const Output &out, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

// Shell_check_help_request: true for exactly three words with "help" second; `short_help` is true when the third
// is "short".
bool help_request(int argc, const char **argv, bool &short_help);

// The common help shape of the commands: the short help prints `short_fmt` with `name` (the "help" listing), the
// full help writes the fixed `usage` text unchanged.  The texts stay with their commands (CLU-exact).
void put_help(const Output &out, bool short_help, const char *short_fmt, const char *name, const char *usage);

// Shell_parse_uint_32 / Shell_parse_number (dump:268650): decimal digits up to the end of the word, wrapping modulo
// 2^32; an empty word gives 0.  False for any other character.
bool parse_uint32(const char *arg, std::uint32_t &out);

// Shell_parse_int_32 (dump:268694): an optional '-' and then like parse_uint32.
bool parse_int32(const char *arg, std::int32_t &out);

// atoi of the C library as the CLU handlers use it (Shell_setSN, the Z-Wave commands): leading white space, an
// optional sign, then decimal digits up to the first other character, wrapping in 32 bits; 0 without digits.
std::int32_t atoi32(const char *arg);

// Handler of one command: `argv` is Context::argv with `argc` words.
using Handler = void (*)(Context &ctx, int argc, const char **argv);

// One entry of the command table; the table ends with an entry whose name is nullptr.
struct Command
{
  const char *name;
  Handler fn;
};

// The 46 commands of the service shell in the order of `?` on the production CLU (docs/grenton.md F-100): the
// Shell_commands table of the dump (line 50024) plus `stat_debug` after `msg_debug`, which the 5.13.02 dump lacks.
// Any other name, `exit` included, answers kInvalidText.
const Command *commands();

// Splits `line` in place into words of isgraph() characters (the separators become NUL); stores at most kMaxArgs
// pointers in `argv` and returns their count.
int tokenize(char *line, char **argv);

// Parses `line` (changed in place), lowers the command name and runs the matching command of ctx.table; writes
// kInvalidText for an unknown name.  An empty line does nothing.
void dispatch(Context &ctx, char *line);

} // namespace telnetshell
