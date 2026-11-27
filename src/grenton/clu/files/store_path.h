#pragma once

// Paths of the Grenton file store on LittleFS (D-05): volume a: is the directory /a, volume m: is /m.  Shared by the
// store (file_store.cpp, file_store_shell.cpp) and its port 24 shell operations (Lua images only, Z-801).  The path
// builders are pure string work (any task); entry_at reads LittleFS (grenton task).

#include "tftp_server.h"

#include <cstddef>
#include <cstdint>

namespace grenton
{

// Room for one store path ("/a/" or "/m/", a name and a ".tmp" suffix).
constexpr size_t kPathCap = 96;

// Builds "/a/<name><suffix>" or "/m/<name><suffix>" in `dst`.  Returns false when it does not fit in `cap` (nothing
// useful is written then).
bool join_path(char *dst, size_t cap, tftp::Volume volume, const char *name, const char *suffix);

// Directory of a volume on LittleFS ("/a" or "/m").
const char *volume_dir(tftp::Volume volume);

// Kind of the LittleFS entry at a path.
enum class Entry : uint8_t
{
  Missing,
  File,
  Dir,
};

// What `path` is; Missing when it does not exist.  Defined in file_store_shell.cpp of the store, used also by its
// shell part on Lua images (Z-801).  Grenton task.
Entry entry_at(const char *path);

// Replaces the whole file at the LittleFS path `path` with `n` bytes of `data` through "<path>.tmp" renamed over it
// (espPlatform file_replace, contract section 30; the rename replaces on LittleFS).  False when the VFS path does not
// fit or a step failed; no temporary file is left then.  Defined in file_store.cpp.  Grenton task.
bool replace_file(const char *path, const void *data, size_t n);

} // namespace grenton
