#pragma once
// Reader of the Grenton file store (file_store.h): a LittleFS file or a memory block (generated files).  Shared by the
// store itself (TFTP and local reads, file_store.cpp) and the port 24 shell part (Lua images only,
// src/grenton/script/shell/file_store_shell.cpp, Z-801).  Grenton task only.
// A file is opened with stdio fopen() on its VFS path after core_fs::probe() (stat(), Z-881): errno of a failed open
// is then the one fopen() set (the Arduino File wrapper logs between the fopen and the caller), and a file that
// exists but did not open is reported as Failed, never as Missing.

#include "grenton/clu/files/file_store.h"

#include <cerrno>
#include <cstdio>
#include <cstring>

#include "core/fs/fs.h"

namespace grenton
{

// TFTP reader: either a LittleFS file or a memory block (generated files).
class FileStore::FsReader final : public tftp::Reader
{
public:
  // Outcome of open_path().
  enum class OpenResult : std::uint8_t
  {
    Opened,  // open, size known
    Missing, // no such file (or a directory)
    Failed,  // the file exists (or stat() failed), but it did not open: a read error
  };

  // Size of the open file or memory block.
  size_t size() const override
  {
    return size_;
  }

  // Copies up to `len` bytes from `offset` (tftp::read_span: a request past the end gives the short last piece, as
  // the Reader contract says); returns 0 at or past the end or when the seek fails, otherwise the bytes read.
  size_t read(size_t offset, uint8_t *dst, size_t len) override
  {
    const size_t n = tftp::read_span(size_, offset, len);
    if (memory_ != nullptr)
    {
      if (n > 0)
      {
        std::memcpy(dst, memory_ + offset, n);
      }
      return n;
    }
    if (file_ == nullptr || n == 0)
    {
      return 0;
    }
    if (std::fseek(file_, static_cast<long>(offset), SEEK_SET) != 0)
    {
      return 0;
    }
    return std::fread(dst, 1, n, file_);
  }

  // Closes the file and forgets the memory block.
  void close() override
  {
    if (file_ != nullptr)
    {
      std::fclose(file_);
      file_ = nullptr;
    }
    memory_ = nullptr;
    size_ = 0;
  }

  // Opens the LittleFS file `path` (file system path, e.g. "/a/MAIN.LUA") for reading.  Missing when stat() says it
  // does not exist or it is a directory (MQX fopen of a directory fails on the CLU; a missing file is a normal answer,
  // e.g. BAD_M.LUA on every boot, and is not logged); Failed when it exists but stat() or fopen() failed (counted and
  // logged by core_fs::note_open_failure, Z-881).
  OpenResult open_path(const char *path)
  {
    close();
    const core_fs::Probe p = core_fs::probe(path);
    if (p.kind == fs_probe::Kind::Missing || p.kind == fs_probe::Kind::Dir)
    {
      return OpenResult::Missing;
    }
    char full[core_fs::kVfsPathCap];
    if (p.kind == fs_probe::Kind::Unreadable || !core_fs::vfs_path(path, full, sizeof full))
    {
      core_fs::note_open_failure(path, p.err);
      return OpenResult::Failed;
    }
    errno = 0;
    file_ = std::fopen(full, "rb");
    if (file_ == nullptr)
    {
      core_fs::note_open_failure(path, errno);
      return OpenResult::Failed;
    }
    core_fs::note_open_ok();
    size_ = p.size;
    return OpenResult::Opened;
  }

  // Serves `size` bytes of `data` (owned by the caller, kept until close()).
  void open_memory(const uint8_t *data, size_t size)
  {
    close();
    memory_ = data;
    size_ = size;
  }

private:
  std::FILE *file_ = nullptr;
  const uint8_t *memory_ = nullptr;
  size_t size_ = 0;
};

} // namespace grenton
