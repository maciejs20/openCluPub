// Directory check of the Grenton file store (see file_store.h) shared by the port 24 shell (`cd`/`dir`) and the TFTP
// request names (dir_exists, also on images without Lua), and the LittleFS helpers of the shell part
// (src/grenton/script/shell/file_store_shell.cpp, Lua images only, Z-801).  Names are store paths ("DIR/NAME").  All
// functions run in the grenton task (Grenton files only from that task).

#include "grenton/clu/files/file_store.h"

#include <cstdio>

#include "clu_volume_owner.h"
#include "core/fs/fs.h"
#include "grenton/clu/files/store_path.h"

namespace grenton
{
namespace
{
// LittleFS path of the store directory `dir` ("" is the volume directory itself, without a trailing '/').
bool dir_path(char *dst, size_t cap, tftp::Volume volume, const char *dir)
{
  if (dir[0] == '\0')
  {
    return std::snprintf(dst, cap, "%s", volume_dir(volume)) < static_cast<int>(cap);
  }
  return join_path(dst, cap, volume, dir, nullptr);
}
} // namespace

// Directory of a volume on LittleFS.
const char *volume_dir(tftp::Volume volume)
{
  return volume == tftp::Volume::M ? clu_volume_owner::kVolumeDirM : clu_volume_owner::kVolumeDirA;
}

// What `path` is, from stat() (core_fs::probe, no open, Z-881); Missing only when it does not exist.  An entry stat()
// could not classify counts as a file, so no shell decision treats it as absent.
Entry entry_at(const char *path)
{
  switch (core_fs::probe(path).kind)
  {
  case fs_probe::Kind::Missing:
    return Entry::Missing;
  case fs_probe::Kind::Dir:
    return Entry::Dir;
  case fs_probe::Kind::File:
  case fs_probe::Kind::Unreadable:
    break;
  }
  return Entry::File;
}

// True when the store directory `dir` exists ("" the volume directory).
bool FileStore::shell_dir_exists(tftp::Volume volume, const char *dir) const
{
  char path[kPathCap];
  return mounted_ && dir_path(path, sizeof path, volume, dir) && entry_at(path) == Entry::Dir;
}

// The TFTP walk of a request name asks the same question as the shell (see shell_dir_exists).
bool FileStore::dir_exists(tftp::Volume volume, const char *dir) const
{
  return shell_dir_exists(volume, dir);
}

} // namespace grenton
