// Stored project check of the Grenton module (grenton.h project_stored()): a:\MAIN.LUA on LittleFS, read by setup()
// before the grenton task starts (serial wait, Z-882).

#include "grenton/grenton.h"

#include <cstdio>

#include "clu_emergency.h"
#include "core/fs/fs.h"

namespace grenton
{

// core_fs::probe() (stat(), not fopen: Z-881) of /a/MAIN.LUA; false when unmounted, unreadable or not a regular
// file.  Any task.
bool project_stored()
{
  char path[32];
  std::snprintf(path, sizeof(path), "/a/%s", clu_emergency::kMainName);
  return core_fs::probe(path).kind == fs_probe::Kind::File;
}

} // namespace grenton
