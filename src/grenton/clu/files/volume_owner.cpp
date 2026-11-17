// Swap of the Grenton volumes per identity at boot (see volume_owner.h); the decisions are in
// lib/clu/clu_volume_owner, this file reads the file system state and does the renames on LittleFS.

#include "grenton/clu/files/volume_owner.h"

#include <LittleFS.h>

#include <cstdio>
#include <cstring>

#include "clu_volume_owner.h"
#include "core/flash_writes.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "grenton/clu/files/store_path.h"

namespace grenton
{
namespace
{
constexpr const char *kTag = "clu";

// Reads the marker (its temporary copy when only that one exists: a write cut before its rename) into `out`;
// "" when there is none.
void read_owner(char (&out)[clu_volume_owner::kNameCap])
{
  out[0] = '\0';
  const char *path = core_fs::present(clu_volume_owner::kOwnerPath)      ? clu_volume_owner::kOwnerPath
                     : core_fs::present(clu_volume_owner::kOwnerTmpPath) ? clu_volume_owner::kOwnerTmpPath
                                                                         : nullptr;
  if (path == nullptr)
  {
    return;
  }
  File file = LittleFS.open(path, "r");
  if (!file)
  {
    return;
  }
  const size_t got = file.read(reinterpret_cast<uint8_t *>(out), sizeof out - 1);
  file.close();
  out[got] = '\0';
}

// Writes `identity` into the marker through its temporary copy renamed over it (atomic in LittleFS, Z-158).  False
// when a step failed.
bool write_owner(const char *identity)
{
  File file = LittleFS.open(clu_volume_owner::kOwnerTmpPath, "w");
  const size_t n = std::strlen(identity);
  if (!file || file.write(reinterpret_cast<const uint8_t *>(identity), n) != n)
  {
    if (file)
    {
      file.close();
    }
    return false;
  }
  file.close();
  if (!LittleFS.rename(clu_volume_owner::kOwnerTmpPath, clu_volume_owner::kOwnerPath))
  {
    return false;
  }
  flash_writes::note("clu_files", n);
  return true;
}

// True when `path` is a directory without entries.
bool empty_dir(const char *path)
{
  File dir = LittleFS.open(path, "r");
  if (!dir || !dir.isDirectory())
  {
    return false;
  }
  File entry = dir.openNextFile();
  const bool empty = !entry;
  if (entry)
  {
    entry.close();
  }
  dir.close();
  return empty;
}

// Creates "/identity" and "/identity/<identity>" (mkdir of an existing directory is harmless).
void make_stash_dirs(const char *identity)
{
  char dir[kPathCap];
  LittleFS.mkdir(clu_volume_owner::kStashRoot);
  const int n = std::snprintf(dir, sizeof dir, "%s/%s", clu_volume_owner::kStashRoot, identity);
  if (n > 0 && static_cast<size_t>(n) < sizeof dir)
  {
    LittleFS.mkdir(dir);
  }
}

// One swap step of `entry` from identity `from` to `to` (clu_volume_owner::entry_actions); false when a rename
// failed or a path did not fit.
bool swap_entry(const char *entry, const char *from, const char *to)
{
  char old_stash[kPathCap];
  char new_stash[kPathCap];
  if (!clu_volume_owner::stash_path(old_stash, sizeof old_stash, from, entry) ||
      !clu_volume_owner::stash_path(new_stash, sizeof new_stash, to, entry))
  {
    return false;
  }
  clu_volume_owner::EntryState st;
  st.live_exists = core_fs::present(entry);
  st.live_empty_dir = st.live_exists && empty_dir(entry);
  st.old_stash_exists = core_fs::present(old_stash);
  st.new_stash_exists = core_fs::present(new_stash);
  const clu_volume_owner::EntryActions a = clu_volume_owner::entry_actions(st);
  if (a.remove_live && !LittleFS.rmdir(entry))
  {
    LOGE(kTag, "volumes: remove of empty %s failed", entry);
    return false;
  }
  if (a.live_to_old && !LittleFS.rename(entry, old_stash))
  {
    LOGE(kTag, "volumes: %s -> %s failed", entry, old_stash);
    return false;
  }
  if (a.new_to_live && !LittleFS.rename(new_stash, entry))
  {
    LOGE(kTag, "volumes: %s -> %s failed", new_stash, entry);
    return false;
  }
  if (a.remove_live || a.live_to_old || a.new_to_live)
  {
    flash_writes::note("clu_files", 0);
  }
  return true;
}

} // namespace

// Plan from the marker, then the swap of every entry, the volume directories again, and the marker last.
bool apply_volume_owner(const char *identity)
{
  char stored[clu_volume_owner::kNameCap];
  read_owner(stored);
  const clu_volume_owner::Plan plan = clu_volume_owner::plan(stored, identity);
  if (plan == clu_volume_owner::Plan::Keep)
  {
    return true;
  }
  if (plan == clu_volume_owner::Plan::Swap)
  {
    // The marker text without its line end is the old identity.
    stored[std::strcspn(stored, "\r\n")] = '\0';
    LOGI(kTag, "volumes: identity %s, project of %s kept aside", identity, stored);
    make_stash_dirs(stored);
    for (const char *entry : clu_volume_owner::kEntries)
    {
      if (!swap_entry(entry, stored, identity))
      {
        return false;
      }
    }
    // The volumes exist on every boot (core_fs makes them at its mount; the swap may have moved them away).
    LittleFS.mkdir("/a");
    LittleFS.mkdir("/m");
  }
  if (!write_owner(identity))
  {
    LOGE(kTag, "volumes: owner marker not written");
    return false;
  }
  if (plan == clu_volume_owner::Plan::Claim)
  {
    LOGI(kTag, "volumes: owned by identity %s", identity);
  }
  return true;
}

} // namespace grenton
