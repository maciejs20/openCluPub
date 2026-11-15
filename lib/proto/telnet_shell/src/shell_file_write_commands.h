#pragma once

// File commands of the port 24 shell that change the Grenton file store volumes a: and m:, with the texts of the
// CLU 5.13.02 handlers: `copy` (Shell_copy dump:456077), `del` (Shell_del dump:456351), `format` (Shell_format
// dump:457034), `mkdir` (Shell_mkdir dump:458819), `ren` (Shell_rename dump:459347) and `rmdir` (Shell_rmdir
// dump:459552).  The volumes keep real directories (LittleFS directories below /a and /m); paths follow
// shell_path.h.  `copy` runs as a job, one chunk per step.  Single-threaded: the task that owns the session.

#include "shell_commands.h"

namespace telnetshell
{

// IO_ERROR of MQX, the initial error_code of Shell_format that "Error while formatting: 0x%x" prints when the
// format fails (hypothesis Z-186: the panel has no MFS error code of its own).
constexpr std::uint32_t kFormatError = 0xffffffffu;

void cmd_copy(Context &ctx, int argc, const char **argv);
void cmd_del(Context &ctx, int argc, const char **argv);
void cmd_format(Context &ctx, int argc, const char **argv);
void cmd_mkdir(Context &ctx, int argc, const char **argv);
void cmd_ren(Context &ctx, int argc, const char **argv);
void cmd_rmdir(Context &ctx, int argc, const char **argv);

// One `copy` step: one chunk; the job ends when the provider reports the end of the copy.
void copy_step(Context &ctx);

// The "%lu %s\n" of Shell_format: `bytes` shifted right by 10 while above 1024, with the unit of BYTE_SIZES
// (dump:46750: "bytes", "kB", "MB", "GB", "TB").
void print_disk_size(const Output &out, std::uint64_t bytes);

} // namespace telnetshell
