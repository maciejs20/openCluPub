// The Storage boxes (class 44) in the hidden file /user-storage.txt of the panel (the CLU keeps them in its GFS flash
// area), for both project engines (the shared store of clu_engine_core storage_store.h): the budget of the store
// (operator NEW-4: cfg::kGrentonStorageMaxBytes), the load at start of the binary snapshot or, for one version, of the
// old text format (NEW-13), and the save after every change (a retry after a failure waits
// cfg::kGrentonStorageRetryMs, Z-154; shown on the dashboard until a save succeeds).  An unreadable file is kept as
// /user-storage.bad before a save may replace it, and is shown on the dashboard (Z-864, audit A3-03); a failed read
// (not a damaged content) gets cfg::kGrentonStorageReadAttempts attempts first (Z-891, A-128).  Grenton task only.

#include "grenton/clu/files/user_storage.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "fs_probe.h"
#include "grenton/internal/runtime.h"
#include "grenton/clu/files/file_store.h"
#include "storage_store.h"
#include "task_loop.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";
namespace store = grenton::runtime::storage_store;

// Reader that first gives back the byte peeked to tell the format, then the rest of the file.
struct PeekedReader
{
  FileStore::ChunkRead read = nullptr;
  void *read_ud = nullptr;
  std::uint8_t first = 0;
  bool first_left = true;
  std::size_t size = 0;     // bytes the file holds
  std::size_t consumed = 0; // bytes taken from `read`, the peeked one included
  bool read_failed = false; // a chunk stopped short of the file size: the read failed, not the content (Z-891)
};

// What the consumer of one read attempt found.
struct LoadAttempt
{
  task_loop::StorageLoad outcome = task_loop::StorageLoad::NoFile;
};

// ChunkRead over a PeekedReader.
std::size_t peeked_read(std::uint8_t *dst, std::size_t n, void *ud)
{
  auto *r = static_cast<PeekedReader *>(ud);
  if (n == 0)
  {
    return 0;
  }
  if (r->first_left)
  {
    r->first_left = false;
    dst[0] = r->first;
    return 1;
  }
  const std::size_t got = r->read(dst, n, r->read_ud);
  r->consumed += got;
  r->read_failed = r->read_failed || fs_probe::read_cut_short(n, got, r->consumed, r->size);
  return got;
}

// Old text format (one version, NEW-13): the whole file into a block for this call, then the line parser.
bool load_text(PeekedReader &reader, std::size_t size)
{
  psram::Array<char> text(static_cast<char *>(psram::allocate(size + 1, "storage_old_file", kTag)));
  if (!text)
  {
    FileStore::note_buffer_no_memory();
  }
  std::size_t got = 0;
  while (text && got < size)
  {
    const std::size_t step = peeked_read(reinterpret_cast<std::uint8_t *>(text.get()) + got, size - got, &reader);
    if (step == 0)
    {
      break;
    }
    got += step;
  }
  if (!text || got != size)
  {
    return false;
  }
  return store::load_text_snapshot(text.get(), size);
}

// Consumer of the file: the binary snapshot, or the old text format told by its first byte.  `ud` is the LoadAttempt
// (Z-864, audit A3-03).  False only for a failed read, which earns another attempt; damaged content answers true with
// outcome Failed and is not read again (Z-891).
bool load_boxes(FileStore::ChunkRead read, void *read_ud, std::size_t size, void *ud)
{
  auto &outcome = static_cast<LoadAttempt *>(ud)->outcome;
  PeekedReader reader{read, read_ud, 0, true, size, 0, false};
  if (size == 0)
  {
    return true;
  }
  if (read(&reader.first, 1, read_ud) != 1)
  {
    outcome = task_loop::StorageLoad::Failed;
    return false;
  }
  reader.consumed = 1;
  if (store::is_text_snapshot(reader.first))
  {
    const bool ok = load_text(reader, size);
    LOGI(kTag, "user storage: old text format %s", ok ? "converted" : "not read");
    outcome = ok ? task_loop::StorageLoad::Loaded : task_loop::StorageLoad::Failed;
    return !reader.read_failed;
  }
  const store::LoadResult result = store::load_snapshot(&peeked_read, &reader, size);
  outcome = result == store::LoadResult::Loaded || result == store::LoadResult::Empty ? task_loop::StorageLoad::Loaded
                                                                                       : task_loop::StorageLoad::Failed;
  if (outcome == task_loop::StorageLoad::Failed)
  {
    LOGW(kTag, "user storage: snapshot not loaded (%u), store empty", static_cast<unsigned>(result));
  }
  return !reader.read_failed;
}

// Reads the file with bounded attempts (op. 2026-10-31, Z-891, A-128): a failed open or read waits and tries again, the
// descriptor closed by read_user_storage in between; the watchdog is fed around each wait.  Returns the result of the
// last read and fills `attempt` from it.  Grenton task, at start.
fs_probe::FileRead read_with_attempts(Runtime &rt, LoadAttempt &attempt)
{
  fs_probe::ReadAttempts attempts(cfg::kGrentonStorageReadAttempts);
  while (true)
  {
    attempt = LoadAttempt{};
    const fs_probe::FileRead read = rt.files->read_user_storage(&load_boxes, &attempt);
    if (!attempts.retry_after(read))
    {
      return read;
    }
    LOGW(kTag, "user storage: read failed (attempt %u), next in %u ms", static_cast<unsigned>(attempts.made()),
         static_cast<unsigned>(cfg::kGrentonStorageReadRetryMs));
    supervisor::feed(supervisor::Task::Grenton);
    vTaskDelay(pdMS_TO_TICKS(cfg::kGrentonStorageReadRetryMs));
    supervisor::feed(supervisor::Task::Grenton);
  }
}

// After a failed load (Z-864, audit A3-03): the unreadable file goes aside as /user-storage.bad; when that fails the
// saves wait, so the only copy is never replaced.  Both shown on the dashboard.  Grenton task.
void note_load_failure(Runtime &rt)
{
  rt.storage_load_failed = true;
  const bool kept = rt.files->keep_bad_user_storage();
  rt.storage_save_blocked = !task_loop::storage_save_allowed(true, kept);
  if (kept)
  {
    LOGW(kTag, "user storage: unreadable file kept as /user-storage.bad");
  }
  else
  {
    LOGE(kTag, "user storage: unreadable file not kept aside, saves wait");
  }
}

// Retry first, then the operator's choice (task_loop::storage_blocked_after_release); logged and published once.
void release_storage_block_impl(Runtime &rt, bool overwrite)
{
  if (!rt.storage_save_blocked || rt.files == nullptr)
  {
    return;
  }
  const bool kept = rt.files->keep_bad_user_storage();
  rt.storage_save_blocked = task_loop::storage_blocked_after_release(kept, overwrite);
  if (kept)
  {
    LOGI(kTag, "user storage: unreadable file kept as /user-storage.bad on request, saves resume");
  }
  else if (!rt.storage_save_blocked)
  {
    LOGW(kTag, "user storage: unreadable file not kept, saves overwrite it on request");
  }
  else
  {
    LOGW(kTag, "user storage: unreadable file still not kept aside, saves wait");
  }
  publish_status();
}

// Producer of the save: the binary snapshot of lib storage.
bool write_boxes(FileStore::ChunkWrite write, void *write_ud, void *)
{
  return store::write_snapshot(write, write_ud);
}

} // namespace

// Operator release of blocked saves.  Grenton task.
void release_storage_block(bool overwrite)
{
  release_storage_block_impl(runtime(), overwrite);
}

// Sets the budget and loads the boxes.  Grenton task, at start (the boxes survive script reloads like the GFS).
void load_user_storage()
{
  Runtime &rt = runtime();
  store::set_budget(cfg::kGrentonStorageMaxBytes);
  if (rt.files_ok && rt.files != nullptr)
  {
    LoadAttempt attempt;
    const fs_probe::FileRead read = read_with_attempts(rt, attempt);
    const task_loop::StorageLoad outcome =
        task_loop::storage_load_outcome(attempt.outcome, read == fs_probe::FileRead::Failed);
    if (task_loop::storage_keep_bad_copy(outcome))
    {
      note_load_failure(rt);
    }
  }
}

// Saves the boxes when they changed and the conditions are met; a failed save waits for the retry period.
void step_save_storage_snapshot(std::uint32_t now)
{
  Runtime &rt = runtime();
  if (rt.work == nullptr || rt.storage_save_blocked || !rt.work->storage_save.due(now) || !store::is_dirty() ||
      !task_loop::should_take_storage_snapshot(rt.files_ok, rt.scripts_loaded, true))
  {
    return;
  }
  if (rt.files->write_user_storage(&write_boxes, nullptr))
  {
    store::note_snapshot_saved();
    if (rt.work->storage_save.note_success())
    {
      LOGI(kTag, "user storage saved again");
    }
  }
  else if (rt.work->storage_save.note_failure(now))
  {
    LOGW(kTag, "user storage save failed, retry every %u ms", static_cast<unsigned>(cfg::kGrentonStorageRetryMs));
  }
}

} // namespace grenton::internal
