// The old object settings file /object-settings.txt of the Lua object classes (versions 0.2.0-0.2.25, migration
// NEW-13 to a:\SETTINGS.USR): the FileStore members that read, size and remove it.  Lua glue of the file store
// (src/grenton/script/, built only with Lua): the file names and the recovery rule are those of lib/clu/clu_objects
// object_settings.  Grenton task only (FileStore is not thread-safe).

#include "grenton/clu/files/file_store.h"

#include <LittleFS.h>

#include "core/fs/fs.h"
#include "core/log.h"
#include "object_settings/object_settings.h"
#include "object_settings/settings_usr.h"

namespace grenton
{
namespace
{
constexpr const char *kTag = "clu";
} // namespace

// Size of the old object settings file or of its .tmp; 0 without either.
size_t FileStore::old_object_settings_bytes() const
{
  if (!mounted_)
  {
    return 0;
  }
  const bool main_exists = core_fs::present(clu_objects::object_settings::kObjectSettingsPath);
  const bool tmp_exists = core_fs::present(clu_objects::object_settings::kObjectSettingsTmpPath);
  const char *path = clu_objects::object_settings::select_object_settings_load_path(main_exists, tmp_exists);
  if (path == nullptr)
  {
    return 0;
  }
  File file = LittleFS.open(path, "r");
  const size_t n = file ? file.size() : 0;
  if (file)
  {
    file.close();
  }
  return n;
}

// Removes the old object settings file and its .tmp; true when both are gone.
bool FileStore::remove_old_object_settings()
{
  if (!mounted_)
  {
    return false;
  }
  bool ok = true;
  for (const char *path : {clu_objects::object_settings::kObjectSettingsPath,
                           clu_objects::object_settings::kObjectSettingsTmpPath})
  {
    if (core_fs::present(path) && !LittleFS.remove(path))
    {
      ok = false;
    }
  }
  return ok;
}

// Reads object settings from /object-settings.txt or recovers from .tmp into dst.
bool FileStore::load_object_settings(char *dst, size_t cap, size_t &size)
{
  size = 0;
  if (!mounted_ || dst == nullptr || cap == 0)
  {
    return false;
  }
  const bool main_exists = core_fs::present(clu_objects::object_settings::kObjectSettingsPath);
  const bool tmp_exists = core_fs::present(clu_objects::object_settings::kObjectSettingsTmpPath);
  const char *path = clu_objects::object_settings::select_object_settings_load_path(main_exists, tmp_exists);
  if (path == nullptr)
  {
    return false;
  }
  File file = LittleFS.open(path, "r");
  if (!file)
  {
    return false;
  }
  const size_t n = file.size();
  if (n + 1 > cap)
  {
    file.close();
    return false;
  }
  const size_t got = file.read(reinterpret_cast<uint8_t *>(dst), n);
  file.close();
  if (got != n)
  {
    return false;
  }
  dst[n] = '\0';
  size = n;
  return true;
}

// Removes the old object settings file, its .tmp and the SETTINGS.USR temp (forget, remove_project_files()); returns
// how many could not be removed, each logged.
size_t FileStore::remove_object_settings_files()
{
  size_t failed = 0;
  if (core_fs::present(clu_objects::object_settings::kObjectSettingsPath) &&
      !LittleFS.remove(clu_objects::object_settings::kObjectSettingsPath))
  {
    ++failed;
    LOGW(kTag, "remove /object-settings.txt failed");
  }
  if (core_fs::present(clu_objects::object_settings::kObjectSettingsTmpPath) &&
      !LittleFS.remove(clu_objects::object_settings::kObjectSettingsTmpPath))
  {
    ++failed;
    LOGW(kTag, "remove /object-settings.txt.tmp failed");
  }
  // A temp of an interrupted SETTINGS.USR write lives outside a:, so Forget removes it here.
  if (core_fs::present(clu_objects::object_settings::kSettingsTempPath) &&
      !LittleFS.remove(clu_objects::object_settings::kSettingsTempPath))
  {
    ++failed;
    LOGW(kTag, "remove /settings-usr.tmp failed");
  }
  return failed;
}

} // namespace grenton
