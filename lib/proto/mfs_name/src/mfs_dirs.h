#pragma once

// MFS current directory of the panel store volumes (CLU file system): set by the port 24 `dir` and `rmdir` through
// IO_IOCTL_CHANGE_CURRENT_DIR, reset to the root by `format`; `hexdump` and a TFTP request name without a leading
// separator are taken relative to it.  It belongs to the file system, so it outlives a shell session and is kept by
// the file store, which is built on every board (with or without the port 24 shell).  Data only, any thread that owns
// the store (the grenton task).

#include <cstddef>

namespace mfs
{

// Longest absolute directory or path kept (a port 24 command line holds 79 characters).
constexpr std::size_t kPathMax = 95;

// The MFS current directory of each volume (index = volume: 0 a:, 1 m:); starts at the root "\".
struct Dirs
{
  char dir[2][kPathMax + 1] = {"\\", "\\"};
};

} // namespace mfs
