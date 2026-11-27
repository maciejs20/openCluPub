#pragma once

// Read-only file commands of the port 24 shell (part 2a) on the Grenton file store volumes a: and m: and their
// directories, with the texts of the CLU 5.13.02 handlers: `cd` (Shell_cd dump:455791), `dir` (Shell_dir
// dump:456510 with _io_mfs_dir_read dump:456807), `read` (Shell_read dump:459010) and `hexdump` (Shell_hexdump
// dump:460518).  Path rules in shell_path.h.  `dir`, `read` and `hexdump` stream their output as a job
// (shell_job.h).  Single-threaded: the task that owns the session.

#include "shell_commands.h"

namespace telnetshell
{

// Volume and store path of `path` taken relative to `device` and `dir` (used when the path names no device), by
// _io_get_dev_for_path and _io_rel2abs; false when the device is not an openClu volume, ".." goes above the root, a
// name is invalid, the path is the root or it does not fit `cap`.
bool resolve_file(const char *path, const char *device, const char *dir, Volume &volume, char *name,
                  std::size_t cap);

// The MFS current directory of `volume` (ctx.mfs, the root without one).
const char *mfs_dir(const Context &ctx, Volume volume);

// IO_IOCTL_CHANGE_CURRENT_DIR of the shell directory (ctx.loc.dir) on `volume`, as `dir` and `rmdir` call it: true
// when that directory exists on the volume, which then becomes its MFS current directory; false (nothing changed)
// otherwise.
bool mfs_change_dir(Context &ctx, Volume volume);

void cmd_cd(Context &ctx, int argc, const char **argv);
void cmd_dir(Context &ctx, int argc, const char **argv);
void cmd_read(Context &ctx, int argc, const char **argv);
void cmd_hexdump(Context &ctx, int argc, const char **argv);

// Starts a streaming job (Read or Pack) over the open file of ctx.data from `pos` to `end`.
void start_stream(Context &ctx, JobKind kind, Volume volume, std::uint32_t pos, std::uint32_t end);

// One step of a Read or Pack job: the next chunk, or the closing text ("\nDone.\n" for `read`, " \n" for
// `diagnostic_pack`) and the end of the job.
void stream_step(Context &ctx);

// One `hexdump` step: one line of 16 bytes, the last line ends the job.
void hexdump_step(Context &ctx);

// One `dir` step: the next file of the volume (printed when it matches the pattern), the end after the last one.
void dir_step(Context &ctx);

} // namespace telnetshell
