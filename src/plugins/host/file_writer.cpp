// File writes for the web UI (docs/clu-plugins.md 4.7): an HTTP handler hands the validated
// content to the cluplug task with write_file() (or asks for a removal with remove_file() or a read with read_file(),
// used by the settings backup) and waits; the cluplug task writes it to LittleFS atomically (.tmp, then rename),
// removes the file or reads it into a new block in service_file_write().
// The hand-off protocol is FileRequestSlot (lib/plugins/plugins_model): the requester fills s_path / s_data only
// while it holds the claim, the cluplug task reads them only while the request is pending.  The copy of the data is a
// block of exactly its length taken by the requester for that one write (PSRAM first) and freed by the cluplug task
// when the write is done (operator 2026-10-16: no buffer held between writes, Z-515).
//
// Thread safety: s_slot (atomics, internal RAM because of compare_exchange); s_path, s_data and
// s_len are handed over by the slot protocol (the block of s_data belongs to the requester until it publishes, then
// to the cluplug task, which frees it); s_serving is written once by the cluplug task.  A read result is handed back
// through s_read_block (atomic, internal RAM): the cluplug task stores the block before it completes the request, the
// requester takes it with exchange(); a block nobody took (the requester timed out) is freed by the cluplug task
// before its next request.  s_read_len is written by the cluplug task before the completion and read by the requester
// after it.

#include "plugins/plugins.h"
#include "plugins/host/host_internal.h"
#include "plugins/host/long_work.h"

#include <Arduino.h>
#include <LittleFS.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "app/app_config.h"
#include "core/file_close.h"
#include "core/flash_writes.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "file_request.h"
#include "plugin_path.h"

namespace plugins
{
namespace
{

constexpr const char *kTag = "cluplug";

// Suffix of the temporary file of an atomic write.
constexpr const char kTmpSuffix[] = ".tmp";

FileRequestSlot s_slot;
char s_path[cfg::kCluPlugFilePathMax] = {};
char *s_data = nullptr; // s_len bytes of the pending write, freed by the cluplug task after it
size_t s_len = 0;
// s_len of a request that removes the file instead of writing it, and of one that reads it.
constexpr size_t kRemoveLen = static_cast<size_t>(-1);
constexpr size_t kReadLen = static_cast<size_t>(-2);
std::atomic<char *> s_read_block{nullptr};
size_t s_read_len = 0;
std::atomic<bool> s_serving{false};

// Writes `len` bytes of `data` to `path` through `path.tmp` and a rename, so a failed write keeps the old file.  The
// rename replaces an existing file atomically (lfs_rename, Z-158).  Returns the result for write_file().  Called
// from the cluplug task; the success log carries the duration, because the pass takes no pin samples during a long
// write (docs/odstepstwa.md A-79, PS-7, Z-752).
FileWriteResult write_atomic(const char *path, const char *data, size_t len)
{
  if (!core_fs::is_mounted())
  {
    LOGW(kTag, "file %s not written: no file system", path);
    return FileWriteResult::NoFiles;
  }
  char tmp[cfg::kCluPlugFilePathMax + sizeof kTmpSuffix] = {};
  std::snprintf(tmp, sizeof tmp, "%s%s", path, kTmpSuffix);
  const uint32_t start_ms = millis();
  File file = LittleFS.open(tmp, "w");
  if (!file)
  {
    LOGE(kTag, "file %s: open failed", tmp);
    return FileWriteResult::WriteFailed;
  }
  const size_t written = file.write(reinterpret_cast<const uint8_t *>(data), len);
  // A failed close leaves a short temporary file: it never replaces the target (Z-920).
  const bool closed = core_file::close_checked(LittleFS, file, tmp);
  if (written != len || !closed)
  {
    LOGE(kTag, "file %s: wrote %u of %u B%s", tmp, static_cast<unsigned>(written), static_cast<unsigned>(len),
         closed ? "" : ", close failed");
    LittleFS.remove(tmp);
    return FileWriteResult::WriteFailed;
  }
  if (!LittleFS.rename(tmp, path))
  {
    LOGE(kTag, "file %s: rename failed", path);
    LittleFS.remove(tmp);
    return FileWriteResult::WriteFailed;
  }
  flash_writes::note("plugin_files", len);
  LOGI(kTag, "file %s written (%u B, %u ms)", path, static_cast<unsigned>(len),
       static_cast<unsigned>(millis() - start_ms));
  return FileWriteResult::Ok;
}

// Removes `path` (a missing file counts as removed).  Called from the cluplug task.
FileWriteResult remove_now(const char *path)
{
  if (!core_fs::is_mounted())
  {
    LOGW(kTag, "file %s not removed: no file system", path);
    return FileWriteResult::NoFiles;
  }
  const bool present = core_fs::present(path);
  if (present && !LittleFS.remove(path))
  {
    LOGE(kTag, "file %s: remove failed", path);
    return FileWriteResult::WriteFailed;
  }
  if (present)
  {
    flash_writes::note("plugin_files", 0);
  }
  LOGI(kTag, "file %s removed", path);
  return FileWriteResult::Ok;
}

// Reads `path` into a new block of its length + 1 (NUL-terminated) and hands it back through s_read_block.  Returns
// the result for read_file().  Called from the cluplug task.
FileWriteResult read_now(const char *path)
{
  if (!core_fs::is_mounted())
  {
    return FileWriteResult::NoFiles;
  }
  if (!core_fs::present(path))
  {
    return FileWriteResult::NotFound;
  }
  File file = LittleFS.open(path, "r");
  if (!file)
  {
    LOGE(kTag, "file %s: open for reading failed", path);
    return FileWriteResult::ReadFailed;
  }
  const size_t size = file.size();
  if (size > cfg::kCluPlugWriteMaxBytes)
  {
    file.close();
    return FileWriteResult::TooLarge;
  }
  char *block = static_cast<char *>(psram::allocate(size + 1));
  if (block == nullptr)
  {
    file.close();
    LOGW(kTag, "file %s: no memory for the %u B read", path, static_cast<unsigned>(size));
    return FileWriteResult::NoMemory;
  }
  const size_t got = file.read(reinterpret_cast<uint8_t *>(block), size);
  file.close();
  if (got != size)
  {
    LOGE(kTag, "file %s: read %u of %u B", path, static_cast<unsigned>(got), static_cast<unsigned>(size));
    psram::release(block);
    return FileWriteResult::ReadFailed;
  }
  block[size] = '\0';
  s_read_len = size;
  s_read_block.store(block, std::memory_order_release);
  return FileWriteResult::Ok;
}

// True when a request of `len` writes data (not a removal or a read).
bool is_write(size_t len)
{
  return len != kRemoveLen && len != kReadLen;
}

// Validates the path, copies the data of a write into a block of its length, hands the request over (`len` =
// kRemoveLen removes the file, kReadLen reads it) and waits for the cluplug task, feeding the request watchdog.
// Without a block for the copy: NoMemory.  On a timeout the request stays queued and may still be done (the cluplug
// task frees the copy, and the block of a read before its next request); the next request gets Busy until it
// completes.  Called from an HTTP handler.
FileWriteResult hand_over(const char *path, const char *data, size_t len, supervisor::WdtRequestGuard &wdt)
{
  if (!s_serving.load(std::memory_order_acquire))
  {
    return FileWriteResult::NotRunning;
  }
  // Only a file directly in the plugin directory (no subdirectory, no "..").
  if (!plugin_path_ok(path, cfg::kCluPlugFilePathMax))
  {
    return FileWriteResult::BadPath;
  }
  if (is_write(len) && (data == nullptr || len > cfg::kCluPlugWriteMaxBytes))
  {
    return FileWriteResult::TooLarge;
  }
  // The copy is taken before the claim, so a refused claim only frees it again.
  char *copy = nullptr;
  if (is_write(len))
  {
    copy = static_cast<char *>(psram::allocate(len > 0 ? len : 1));
    if (copy == nullptr)
    {
      LOGW(kTag, "file %s: no memory for the %u B copy", path, static_cast<unsigned>(len));
      return FileWriteResult::NoMemory;
    }
    std::memcpy(copy, data, len);
  }
  if (!s_slot.try_claim())
  {
    psram::release(copy);
    return FileWriteResult::Busy;
  }
  std::snprintf(s_path, sizeof s_path, "%s", path);
  s_data = copy;
  s_len = len;
  const uint32_t id = s_slot.publish();

  const uint32_t started = static_cast<uint32_t>(millis());
  uint8_t result = 0;
  while (!s_slot.result(id, result))
  {
    const uint32_t waited = static_cast<uint32_t>(millis()) - started;
    // Past the limit the request is cancelled, so a 503 never hides a write done later (Z-863 A4-05).  A cancel
    // that lost (the write is under way) waits once more for the real result.
    if (waited > cfg::kCluPlugFileWaitMs && s_slot.cancel(id))
    {
      LOGW(kTag, "file %s: no result within %u ms, cancelled", path, static_cast<unsigned>(cfg::kCluPlugFileWaitMs));
      return FileWriteResult::Timeout;
    }
    if (waited > 2u * cfg::kCluPlugFileWaitMs)
    {
      LOGW(kTag, "file %s: write started but no result within %u ms", path,
           static_cast<unsigned>(2u * cfg::kCluPlugFileWaitMs));
      return FileWriteResult::Timeout;
    }
    wdt.feed();
    vTaskDelay(pdMS_TO_TICKS(cfg::kCluPlugFastPeriodMs));
  }
  return static_cast<FileWriteResult>(result);
}

} // namespace

namespace host
{

// Starts accepting write_file() requests (the data block of each write is taken by its requester).
void init_file_writer()
{
  s_serving.store(true, std::memory_order_release);
}

// Direct write on the cluplug task (the caller is already there; no hand-over).
bool write_file_now(const char *path, const char *data, size_t len)
{
  return write_atomic(path, data, len) == FileWriteResult::Ok;
}

// Takes a pending request, if any, writes (removes, reads) it under its own supervisor stage, frees the copy of its
// data and stores the result (the copy is freed before complete(): the next requester may claim the slot right after
// it).  A read block a timed-out requester never took is freed first.
void service_file_write()
{
  uint32_t id = 0;
  if (!s_slot.pending(id))
  {
    return;
  }
  supervisor::mark(supervisor::Task::CluPlug, supervisor::Stage::CluPluginFile);
  // A LittleFS write is long work: below httpd for its duration (Z-770).
  const LongWorkGuard low;
  psram::release(s_read_block.exchange(nullptr, std::memory_order_acq_rel));
  FileWriteResult result = FileWriteResult::Ok;
  if (!s_slot.start(id))
  {
    // The requester gave up before the start (Z-863 A4-05): the file stays untouched.
    result = FileWriteResult::Timeout;
  }
  else if (s_len == kRemoveLen)
  {
    result = remove_now(s_path);
  }
  else if (s_len == kReadLen)
  {
    result = read_now(s_path);
  }
  else
  {
    result = write_atomic(s_path, s_data, s_len);
  }
  psram::release(s_data);
  s_data = nullptr;
  s_slot.complete(id, static_cast<uint8_t>(result));
  supervisor::feed(supervisor::Task::CluPlug);
}

} // namespace host

// Write request: see hand_over().  Called from an HTTP handler.
FileWriteResult write_file(const char *path, const char *data, size_t len, supervisor::WdtRequestGuard &wdt)
{
  // The remove and read markers are never a valid length of a write.
  return is_write(len) ? hand_over(path, data, len, wdt) : FileWriteResult::TooLarge;
}

// Remove request: see hand_over().  Called from an HTTP handler.
FileWriteResult remove_file(const char *path, supervisor::WdtRequestGuard &wdt)
{
  return hand_over(path, nullptr, kRemoveLen, wdt);
}

// Read request: see hand_over() and read_now(); the block of a successful read is taken here, so a later request
// cannot free it.  Called from an HTTP handler (the httpd task, the only requester).
FileWriteResult read_file(const char *path, char *&out, size_t &len, supervisor::WdtRequestGuard &wdt)
{
  out = nullptr;
  len = 0;
  const FileWriteResult r = hand_over(path, nullptr, kReadLen, wdt);
  if (r != FileWriteResult::Ok)
  {
    return r;
  }
  out = s_read_block.exchange(nullptr, std::memory_order_acq_rel);
  if (out == nullptr)
  {
    return FileWriteResult::ReadFailed;
  }
  len = s_read_len;
  return FileWriteResult::Ok;
}

} // namespace plugins
