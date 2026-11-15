// a:\SETTINGS.USR of the panel (A-46 withdrawn in 0.2.26): the MD5 hook of lib object_settings over the ROM MD5, the
// read of the file at every start of the scripts (l_module_settings_init: a reload is the panel's CLU boot, A-1, so
// changes not flushed yet are lost like at a CLU reset, operator NEW-12), the flush every 15 s with up to 4 tries 1 s
// apart (l_module_settings_task) written by temp + rename through the file store, and for one version the migration
// of the old text file /object-settings.txt (NEW-13: staged for the plugins when SETTINGS.USR does not exist, removed
// after the first flush).  Grenton task only.

#include "grenton/script/script.h"

#include "core/log.h"
#include "core/psram.h"
#include "grenton/clu/files/file_store.h"
#include "object_settings/object_settings.h"
#include "object_settings/settings_usr.h"
#include "task_loop.h"

#include <esp_rom_md5.h>

#include <cassert>

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";
namespace os = clu_objects::object_settings;

// Flush timing (l_module_settings_task) and the logged state of the last try (logged once per change).
os::FlushTimer s_flush_timer;
bool s_flush_failing = false;
// The old text file was found at a start: removed once a:\SETTINGS.USR exists (read at the start or written).
bool s_old_file = false;
bool s_settings_file = false;
// Dashboard flag (Z-864, audit A3-04): a restore that was not Ok or a failed write, cleared by a successful write.
bool s_failed = false;
// The file exists but could not be read at the last start of the scripts (Z-891): its records are not in memory, so
// flushes wait for the next start of the scripts, which reads it again.
bool s_restore_read_failed = false;
// The waiting flush is logged once per start of the scripts.
bool s_flush_wait_logged = false;

// MD5 hook of lib object_settings: MD5_Init, MD5_Update of every piece, MD5_Final with the ROM functions.
void rom_md5(const os::Bytes *parts, int count, std::uint8_t out[os::kHashSize])
{
  md5_context_t ctx;
  esp_rom_md5_init(&ctx);
  for (int i = 0; i < count; ++i)
  {
    esp_rom_md5_update(&ctx, parts[i].data, static_cast<std::uint32_t>(parts[i].len));
  }
  esp_rom_md5_final(out, &ctx);
}

// Consumer of the file read: the records go to the list of lib object_settings.
bool restore_records(FileStore::ChunkRead read, void *read_ud, std::size_t size, void *)
{
  const os::RestoreResult result = os::restore(read, read_ud, size);
  const bool ok = result == os::RestoreResult::Ok;
  if (!ok)
  {
    LOGW(kTag, "SETTINGS.USR: not every record restored (%u)", static_cast<unsigned>(result));
  }
  s_failed = task_loop::object_settings_failed_after(
      s_failed, ok ? task_loop::SettingsEvent::RestoreOk : task_loop::SettingsEvent::RestoreFailed);
  return true;
}

// Stages the old text file for the migration (its block lives until the first flush or the next start).
void stage_old_file(FileStore &files)
{
  const std::size_t n = files.old_object_settings_bytes();
  if (n == 0)
  {
    return;
  }
  s_old_file = true;
  psram::Array<char> text(static_cast<char *>(psram::allocate(n + 1, "object_settings_old_file", kTag)));
  std::size_t got = 0;
  if (!text)
  {
    FileStore::note_buffer_no_memory();
  }
  if (!text || !files.load_object_settings(text.get(), n + 1, got) || !os::legacy_stage(text.get(), got))
  {
    LOGW(kTag, "object-settings.txt: not migrated");
    return;
  }
  LOGI(kTag, "object-settings.txt: %u B staged for the migration to SETTINGS.USR", static_cast<unsigned>(got));
}

// Producer of the flush: the records through lib object_settings into the file opened by the store.
bool write_records(FileStore::ChunkWrite write, void *write_ud, void *)
{
  os::FileSink sink;
  sink.open = [](void *) { return true; };
  sink.write = write;
  sink.ud = write_ud;
  return os::flush(sink);
}

} // namespace

// Installs the MD5 hook and starts the flush timer.  Grenton task, at start.
void start_object_settings(std::uint32_t now)
{
  os::set_md5(&rom_md5);
  s_flush_timer.start(now);
}

// l_module_settings_init at a start of the scripts: the records of a:\SETTINGS.USR, none without the file; then the
// old text file staged when SETTINGS.USR does not exist yet.  Grenton task, before the start of main.lua.
void restore_object_settings()
{
  Runtime &rt = runtime();
  os::legacy_clear();
  s_old_file = false;
  s_settings_file = false;
  if (!rt.files_ok || rt.files == nullptr)
  {
    os::clear();
    return;
  }
  const fs_probe::FileRead read = rt.files->read_volume_stream(tftp::Volume::A, os::kSettingsFile, &restore_records,
                                                               nullptr, os::kSettingsTempPath);
  s_restore_read_failed = read == fs_probe::FileRead::Failed;
  s_flush_wait_logged = false;
  if (s_restore_read_failed)
  {
    os::clear();
    s_failed = task_loop::object_settings_failed_after(s_failed, task_loop::SettingsEvent::RestoreFailed);
    LOGE(kTag, "SETTINGS.USR: exists but not read, flushes wait");
  }
  else if (read == fs_probe::FileRead::Missing)
  {
    os::clear();
    stage_old_file(*rt.files);
  }
  else
  {
    s_settings_file = true;
    s_old_file = rt.files->old_object_settings_bytes() > 0;
  }
}

// One flush try when the timer is due (only after a change, l_module_settings_flush_to_memory), written by temp +
// rename; the old text file goes after the first successful one.  Grenton task, every loop pass.
void step_flush_object_settings(std::uint32_t now)
{
  Runtime &rt = runtime();
  if (!s_flush_timer.due(now))
  {
    return;
  }
  bool ok = true;
  if (os::pending() && !task_loop::object_settings_flush_allowed(s_restore_read_failed))
  {
    if (!s_flush_wait_logged)
    {
      LOGW(kTag, "SETTINGS.USR: change not written, the stored file was not read");
    }
    s_flush_wait_logged = true;
    s_flush_timer.done(false, now);
    return;
  }
  if (os::pending())
  {
    ok = rt.files_ok && rt.files != nullptr &&
         rt.files->write_volume_replace(tftp::Volume::A, os::kSettingsFile, os::kSettingsTempPath,
                                        &write_records, nullptr);
    // Only a real write changes the dashboard flag (a pass without a change keeps a failed restore shown).
    s_failed = task_loop::object_settings_failed_after(
        s_failed, ok ? task_loop::SettingsEvent::FlushOk : task_loop::SettingsEvent::FlushFailed);
    if (!ok)
    {
      // The flush cleared the change before writing; a failed write leaves it pending again.
      if (!s_flush_failing)
      {
        LOGW(kTag, "SETTINGS.USR: write failed, retry");
      }
      s_flush_failing = true;
    }
    else
    {
      s_flush_failing = false;
      s_settings_file = true;
    }
  }
  if (ok && s_old_file && s_settings_file && rt.files != nullptr)
  {
    s_old_file = !rt.files->remove_old_object_settings();
    os::legacy_clear();
    LOGI(kTag, "object-settings.txt removed after the migration");
  }
  s_flush_timer.done(ok, now);
}

// See script.h.
bool object_settings_failed()
{
  return s_failed;
}

} // namespace grenton::internal
