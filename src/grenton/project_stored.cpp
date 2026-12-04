// Stored project checks of the Grenton module (grenton.h project_stored(), bad_main_stored()): a:\MAIN.LUA and
// a:\BAD_M.LUA on LittleFS; project_stored() is read by setup() before the grenton task starts (serial wait, Z-882).

#include "grenton/grenton.h"

#include <cstdio>

#include "clu_emergency.h"
#include "core/fs/fs.h"

namespace grenton
{

namespace
{

// True when /a/<name> is a regular file (core_fs::probe(), stat() not fopen: Z-881); false when unmounted.
bool stored_on_a(const char *name)
{
  char path[32];
  std::snprintf(path, sizeof(path), "/a/%s", name);
  return core_fs::probe(path).kind == fs_probe::Kind::File;
}

} // namespace

// core_fs::probe() (stat(), not fopen: Z-881) of /a/MAIN.LUA; false when unmounted, unreadable or not a regular
// file.  Any task.
bool project_stored()
{
  return stored_on_a(clu_emergency::kMainName);
}

// core_fs::probe() of /a/BAD_M.LUA, as project_stored().  Any task.
bool bad_main_stored()
{
  return stored_on_a(clu_emergency::kBadMainName);
}

} // namespace grenton
