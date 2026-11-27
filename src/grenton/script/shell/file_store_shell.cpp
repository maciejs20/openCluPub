// Port 24 shell part of the Grenton file store (see file_store.h), built only with the Lua engine (features.py "lua",
// Z-801): the shell reader and build buffer (`type`, `diagnostic_pack`), the directory listing of `dir`, `copy` in
// chunks through a temporary file, `del`, `ren`, `mkdir`, `rmdir`, the empty file of `mem` and `format` of a volume.
// Names are store paths ("DIR/NAME", built and checked by the shell, never leaving the volume).  All functions run in
// the grenton task (Grenton files only from that task).

#include "grenton/clu/files/file_store.h"

#include <LittleFS.h>

#include <cstring>
#include <new>

#include "app/app_config.h"
#include "core/file_close.h"
#include "core/flash_writes.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/psram.h"
#include "grenton/clu/files/fs_reader.h"
#include "grenton/clu/files/store_path.h"

namespace grenton
{
namespace
{
constexpr const char *kTag = "clu";

// True when the directory that holds the store path `name` exists (the volume directory for a name at the root).
bool parent_exists(tftp::Volume volume, const char *name)
{
  const char *slash = std::strrchr(name, '/');
  if (slash == nullptr)
  {
    return true;
  }
  char parent[kPathCap];
  const size_t n = static_cast<size_t>(slash - name);
  if (n + 1 > sizeof parent)
  {
    return false;
  }
  std::memcpy(parent, name, n);
  parent[n] = '\0';
  char path[kPathCap];
  return join_path(path, sizeof path, volume, parent, nullptr) && entry_at(path) == Entry::Dir;
}
} // namespace

// Builds file `name` with the generator into the shell buffer; the buffer (cfg::kGrentonGeneratedFileMaxBytes, PSRAM
// first) is allocated on demand and released by shell_close().
bool FileStore::shell_generate(tftp::Volume volume, const char *name, size_t &size)
{
  size = 0;
  if (shell_.buf == nullptr)
  {
    shell_.buf =
        static_cast<uint8_t *>(psram::allocate(cfg::kGrentonGeneratedFileMaxBytes, "shell_generated_file", kTag));
    if (shell_.buf == nullptr)
    {
      LOGW(kTag, "shell generated file buffer missing");
      note_buffer_no_memory();
      return false;
    }
  }
  return generated_ != nullptr && generated_(volume, name, shell_.buf, cfg::kGrentonGeneratedFileMaxBytes, size, user_);
}

// The entries of a store directory in directory order.
bool FileStore::shell_list(tftp::Volume volume, const char *dir, size_t index, char *name, size_t cap, uint32_t &size,
                           bool &is_dir, int64_t &mtime)
{
  return stored_entry(volume, dir, index, name, cap, size, is_dir, mtime);
}

// Opens a stored file from LittleFS with the shell reader.
bool FileStore::shell_open(tftp::Volume volume, const char *name, uint32_t &size)
{
  static FsReader storage;
  shell_.reader = &storage;
  shell_.reader->close();
  size = 0;
  char path[kPathCap];
  if (!mounted_ || !join_path(path, sizeof path, volume, name, nullptr) ||
      shell_.reader->open_path(path) != FsReader::OpenResult::Opened)
  {
    return false;
  }
  size = static_cast<uint32_t>(shell_.reader->size());
  return true;
}

// Builds `name` with the generator and opens it from the shell buffer with the shell reader (the stored file is not
// touched).
bool FileStore::shell_open_built(tftp::Volume volume, const char *name, uint32_t &size)
{
  static FsReader storage;
  shell_.reader = &storage;
  shell_.reader->close();
  size = 0;
  size_t n = 0;
  if (!shell_generate(volume, name, n))
  {
    return false;
  }
  shell_.reader->open_memory(shell_.buf, n);
  size = static_cast<uint32_t>(n);
  return true;
}

// Copies from the file of shell_open(); 0 without one.  Not inlined into the copy functions of this file: one copy
// keeps the image as large as before the move (Z-801).
[[gnu::noinline]] size_t FileStore::shell_read(uint32_t offset, uint8_t *dst, size_t len)
{
  return shell_.reader != nullptr ? shell_.reader->read(offset, dst, len) : 0;
}

// Closes the file of shell_open(), releases the build buffer and closes the kept directory walk.  Not inlined, like
// shell_read().
[[gnu::noinline]] void FileStore::shell_close()
{
  if (shell_.reader != nullptr)
  {
    shell_.reader->close();
  }
  psram::release(shell_.buf);
  shell_.buf = nullptr;
  close_shell_walk();
}

// State of one shell copy: the temporary target file, its final and temporary ("<dst>.cpt", distinct from the TFTP
// writer's "<dst>.tmp") paths, the source size and position.
struct FileStore::ShellCopy
{
  File file;
  char final_path[kPathCap] = {};
  char tmp_path[kPathCap] = {};
  uint32_t size = 0;
  uint32_t pos = 0;
};

// Opens the source (a stored file) with the shell reader, then the temporary target "<dst>.cpt".  A previous
// unfinished copy is dropped first.  A copy that would exceed the store limits (cfg::kGrentonFileMaxBytes,
// cfg::kGrentonStoreMaxBytes, operator 2026-10-17, I-19) gives NoDest like a failed fopen.
FileStore::ShellCopyOpen FileStore::shell_copy_open(tftp::Volume src_volume, const char *src, tftp::Volume dst_volume,
                                                    const char *dst)
{
  shell_copy_abort();
  void *block = psram::allocate(sizeof(ShellCopy));
  if (block == nullptr)
  {
    note_buffer_no_memory();
    return ShellCopyOpen::NoMemory;
  }
  shell_.copy = new (block) ShellCopy();
  uint32_t size = 0;
  if (!mounted_ || !shell_open(src_volume, src, size))
  {
    shell_copy_free();
    return ShellCopyOpen::NoSource;
  }
  // fopen(dest, "w") fails for a directory and for a name in a missing directory.
  if (!join_path(shell_.copy->final_path, kPathCap, dst_volume, dst, nullptr) ||
      !join_path(shell_.copy->tmp_path, kPathCap, dst_volume, dst, ".cpt") ||
      entry_at(shell_.copy->final_path) == Entry::Dir || !parent_exists(dst_volume, dst))
  {
    shell_close();
    shell_copy_free();
    return ShellCopyOpen::NoDest;
  }
  if (tftp::exceeds_store_limits(size, store_bytes(), stored_file_bytes(dst_volume, dst), cfg::kGrentonFileMaxBytes,
                                 cfg::kGrentonStoreMaxBytes))
  {
    LOGW(kTag, "shell copy: %s over the store limits", dst);
    shell_close();
    shell_copy_free();
    return ShellCopyOpen::NoDest;
  }
  shell_.copy->file = LittleFS.open(shell_.copy->tmp_path, "w");
  if (!shell_.copy->file)
  {
    shell_close();
    shell_copy_free();
    return ShellCopyOpen::NoDest;
  }
  shell_.copy->size = size;
  return ShellCopyOpen::Ok;
}

// One chunk of cfg::kGrentonShellCopyChunk bytes from the shell reader into the temporary file; the end of the
// source, a short read or a short write ends the copy (like the do-while of Shell_copy).
bool FileStore::shell_copy_step()
{
  if (shell_.copy == nullptr)
  {
    return false;
  }
  uint8_t buf[cfg::kGrentonShellCopyChunk];
  const uint32_t left = shell_.copy->size - shell_.copy->pos;
  const size_t want = left < sizeof buf ? left : sizeof buf;
  const size_t got = want > 0 ? shell_read(shell_.copy->pos, buf, want) : 0;
  const size_t written = got > 0 ? shell_.copy->file.write(buf, got) : 0;
  shell_.copy->pos += static_cast<uint32_t>(written);
  if (got == 0 || got < want || written != got || shell_.copy->pos >= shell_.copy->size)
  {
    shell_copy_finish();
    return false;
  }
  return true;
}

// Ends a copy: the temporary file is renamed over the target (atomic in LittleFS, Z-158, as in the TFTP writer), the
// reader closes and the volume sizes are counted again.  A failed checked close (Z-920) or rename drops the temporary
// file, so it does not count against the store.
void FileStore::shell_copy_finish()
{
  const bool closed = core_file::close_checked(LittleFS, shell_.copy->file, shell_.copy->tmp_path);
  shell_close();
  if (!closed)
  {
    LOGW(kTag, "shell copy: close of %s failed", shell_.copy->tmp_path);
    LittleFS.remove(shell_.copy->tmp_path);
  }
  else if (!LittleFS.rename(shell_.copy->tmp_path, shell_.copy->final_path))
  {
    LOGW(kTag, "shell copy: rename to %s failed", shell_.copy->final_path);
    LittleFS.remove(shell_.copy->tmp_path);
  }
  else
  {
    flash_writes::note("shell", shell_.copy->pos);
  }
  shell_copy_free();
  recount();
}

// Drops an unfinished copy and its temporary file.
void FileStore::shell_copy_abort()
{
  if (shell_.copy == nullptr)
  {
    return;
  }
  shell_.copy->file.close();
  shell_close();
  LittleFS.remove(shell_.copy->tmp_path);
  shell_copy_free();
}

// Destroys the copy state and returns its block.
void FileStore::shell_copy_free()
{
  shell_.copy->~ShellCopy();
  psram::release(shell_.copy);
  shell_.copy = nullptr;
}

// Removes a stored file; a directory is refused like MFS_Delete_file (attribute 0x10).
bool FileStore::shell_delete(tftp::Volume volume, const char *name)
{
  char path[kPathCap];
  if (!mounted_ || !join_path(path, sizeof path, volume, name, nullptr) || entry_at(path) != Entry::File)
  {
    return false;
  }
  const bool ok = LittleFS.remove(path);
  recount();
  return ok;
}

// Renames or moves a file or directory within one volume; an existing target is an error (MFS does not replace it)
// and the target directory must exist.  LittleFS itself refuses to move a directory into itself.
bool FileStore::shell_rename(tftp::Volume volume, const char *from, const char *to)
{
  char old_path[kPathCap];
  char new_path[kPathCap];
  if (!mounted_ || !join_path(old_path, sizeof old_path, volume, from, nullptr) ||
      !join_path(new_path, sizeof new_path, volume, to, nullptr) || !core_fs::present(old_path) ||
      core_fs::present(new_path) || !parent_exists(volume, to))
  {
    return false;
  }
  const bool ok = LittleFS.rename(old_path, new_path);
  if (ok)
  {
    flash_writes::note("shell", 0);
  }
  recount();
  return ok;
}

// Creates a directory: the name must be free and its parent must exist (LittleFS mkdir creates no parents, and
// VFSImpl::mkdir answers true for an existing directory, so both are checked first).
bool FileStore::shell_mkdir(tftp::Volume volume, const char *dir)
{
  char path[kPathCap];
  if (!mounted_ || dir[0] == '\0' || !join_path(path, sizeof path, volume, dir, nullptr) ||
      entry_at(path) != Entry::Missing || !parent_exists(volume, dir))
  {
    return false;
  }
  const bool ok = LittleFS.mkdir(path);
  if (ok)
  {
    flash_writes::note("shell", 0);
  }
  return ok;
}

// Removes an empty directory below the volume directory.
bool FileStore::shell_rmdir(tftp::Volume volume, const char *dir)
{
  char path[kPathCap];
  if (!mounted_ || dir[0] == '\0' || !join_path(path, sizeof path, volume, dir, nullptr) ||
      entry_at(path) != Entry::Dir)
  {
    return false;
  }
  File folder = LittleFS.open(path);
  File first = folder ? folder.openNextFile() : File();
  const bool empty = folder && !first;
  first.close();
  folder.close();
  const bool ok = empty && LittleFS.rmdir(path);
  if (ok)
  {
    flash_writes::note("shell", 0);
  }
  return ok;
}

// fopen(name, "w") and fclose: an empty file (an existing one is truncated), the volume sizes counted again.
bool FileStore::shell_create_empty(tftp::Volume volume, const char *name)
{
  char path[kPathCap];
  if (!mounted_ || !join_path(path, sizeof path, volume, name, nullptr) || entry_at(path) == Entry::Dir)
  {
    return false;
  }
  File file = LittleFS.open(path, "w");
  if (!file)
  {
    return false;
  }
  file.close();
  flash_writes::note("shell", 0);
  recount();
  return true;
}

// Drops TFTP transfers and a shell copy, removes the files and subdirectories of the volume directory, stores the
// label (empty: none, like a format without a label) and reports the free space.
bool FileStore::shell_format(tftp::Volume volume, const char *label, uint64_t &free_bytes)
{
  free_bytes = 0;
  if (!mounted_)
  {
    return false;
  }
  drop_transfers();
  shell_copy_abort();
  shell_close();
  const size_t failed = remove_dir_files(volume_dir(volume));
  const bool label_ok = save_label(volume, label);
  recount();
  const uint64_t total = LittleFS.totalBytes();
  const uint64_t used = LittleFS.usedBytes();
  free_bytes = used <= total ? total - used : 0;
  LOGI(kTag, "shell format %s: %u file(s) left", volume_dir(volume), static_cast<unsigned>(failed));
  return failed == 0 && label_ok;
}

} // namespace grenton
