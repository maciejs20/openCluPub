#pragma once

// Long output of the port 24 shell split into steps: `read`, `hexdump`, `dir`, `lsmod`, `tfbus_ver`, `update`,
// `diagnostic_pack` and `copy` (one chunk per step, no output) start a job, and so do `ipconfig staticip`, `dhcp` and
// `unbind`, which wait for the network side (one check per step, the text when it has finished) instead of printing
// everything at once, and the session runs one step at a time while the server has room in the output buffer
// (Session::pump).  Every step writes at most kStepOutputMax characters before encoding and reads at most one file
// chunk, so one pass of the grenton task stays short and the output buffer never overflows.  The CLU prints the same
// text in one call (its shell has a task of its own); the split changes only the timing, not the text.
// Single-threaded: the task that owns the session.

#include "shell_data.h"
#include "shell_update.h"

#include <cstddef>
#include <cstdint>

namespace telnetshell
{

struct Context;

// Bytes of a file a `read` or `diagnostic_pack` step copies.
constexpr std::size_t kReadChunk = 128;
// Most characters one step writes before the NVT encoding (a `dir` line with the longest name is the largest).
constexpr std::size_t kStepOutputMax = 256;
// Longest `dir` pattern kept.
constexpr std::size_t kPatternMax = kFileNameMax;

enum class JobKind : std::uint8_t
{
  None,
  Read,
  Hexdump,
  Dir,
  Lsmod,
  Pack,
  Copy,
  Bind,
  TfbusVer,
  Update,
};

// State of the running job.  `pos` is the file offset (read, hexdump, pack) or the entry index (dir, lsmod).
struct Job
{
  JobKind kind = JobKind::None;
  Volume volume = Volume::A;
  std::uint32_t pos = 0;
  // read: offset after the last byte to print; lsmod: number of devices in the copy.
  std::uint32_t end = 0;
  // lsmod: section (0 TF-Bus, 1 items, 2 1-Wire); dir: line format (1 unix, 2 MS-DOS, 3 names only); read: 1 when
  // the stream ends at the end of the file before the count, so the CLU loop prints the EOF of fgetc as 0xFF.
  std::uint8_t stage = 0;
  // lsmod: lines printed in the section so far (the "(%d)" of the next line); dir: the "." and ".." entries a
  // subdirectory lists before its store entries (0 at the root, 2 below it).
  std::uint32_t count = 0;
  // lsmod: owner slot after which the next module line is searched (-1 at the start of a section).
  std::int32_t after = -1;
  // dir: search attribute of the attribute letters (shell_volume.h).
  std::uint8_t search = 0;
  char pattern[kPatternMax + 1] = {};
  // dir: the pattern is the name before a trailing separator, matched against the 8.3 names only (P-41 decoded,
  // shell_file_commands.cpp dir_target).
  bool short83 = false;
  // dir: store path of the listed directory ("" for the root).
  char dir[kFileNameMax + 1] = {};
  // Bind: the binding and whether the network side took it (a busy `dhcp` tries again in the next step).
  BindRequest bind{};
  bool bind_started = false;
  // Update: the header of the file and the MD5 of its payload (stage 0: hash check, 1: the module writes).
  UpdateHeader update{};
  Md5 md5{};
};

// True while a job runs.
bool job_active(const Context &ctx);

// Runs one step of the job; the job ends (kind None, file closed) after its last step.
void job_step(Context &ctx);

// Ends the job at once (closed session): closes the file.
void job_abort(Context &ctx);

} // namespace telnetshell
