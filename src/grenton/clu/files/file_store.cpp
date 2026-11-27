// Grenton files on LittleFS (D-05): volumes a: and m: as directories /a and /m of the file
// system (with the subdirectories the port 24 shell creates), devices.json and user-storage.txt in its
// root, the CLU log /a/LOG.TXT, and the files openClu generates instead of storing them (CONFIG.JSON,
// DIAGNOSTIC_PACK.JSON, ...).
// Serves TFTP through the tftp::Reader / tftp::Writer adapters.  The file system itself is
// mounted by core_fs (D-25); this store only checks that it is.
// All functions run in the grenton task (Grenton files only from that task).

#include "grenton/clu/files/file_store.h"
#include "grenton/clu/files/fs_reader.h"

#include "grenton/clu/files/store_path.h"
#include "grenton/clu/files/volume_owner.h"

#include <LittleFS.h>
#include <dirent.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string_view>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/file_close.h"
#include "file_replace.h"
#include "core/flash_writes.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "cjson_print.h"
#include "clu_volume_owner.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "task_loop.h"

namespace grenton
{

// The file system dirs created at mount start with the CLU volume dirs (one source: clu_volume_owner).
static_assert(std::string_view(cfg::kFsDirs[0]) == clu_volume_owner::kVolumeDirA &&
              std::string_view(cfg::kFsDirs[1]) == clu_volume_owner::kVolumeDirM);
namespace
{
constexpr const char *kTag = "clu";
// Largest file openClu builds (CONFIG.JSON, CONFIG.TXT, DIAGNOSTIC_PACK.JSON, CLOUD-PUBLIC.CRT): board limit; its
// buffer is taken per operation (PSRAM first) and a missing block refuses the operation (logged by the caller).
constexpr size_t kGeneratedCap = cfg::kGrentonGeneratedFileMaxBytes;
constexpr const char *kCluLogPath = "/a/LOG.TXT";
// Refused per-operation file buffers (FileStore::note_buffer_no_memory; static, so in SRAM where fetch_add is valid).
std::atomic<uint32_t> s_buffer_no_memory{0};
// Volume labels of `format` (outside /a and /m, so no listing shows them), one per volume.
constexpr const char *kLabelPathA = "/label_a";
constexpr const char *kLabelPathM = "/label_m";
// Name of the CLU log inside /a, as the directory walk of recount() returns it.
constexpr const char *kCluLogName = "LOG.TXT";
// Upper bound of entries (files and directories) removed from one volume by remove_dir_files() (an OM project has a
// few dozen); bounds the loop even if the file system kept returning the same entry.
constexpr int kRemoveFilesMax = 512;

// Path of the label file of `volume`.
const char *label_path(tftp::Volume volume)
{
  return volume == tftp::Volume::M ? kLabelPathM : kLabelPathA;
}

// Directory walk of the shell `dir` job kept open across its steps (grenton task only): `folder` of `path`, the next
// entry it returns has number `next`.  A request for another directory or another number reopens it.  readdir() and
// stat() only (core_fs::open_dir, core_fs::probe): no entry is opened, so a full descriptor table cannot end the
// listing early (Z-881).
struct DirWalk
{
  DIR *folder = nullptr;
  char path[kPathCap] = "";
  size_t next = 0;
};
DirWalk s_walk;

// Closes the kept directory walk (end of the listing, a change of the store or shell_close()).
void close_walk()
{
  if (s_walk.folder != nullptr)
  {
    closedir(s_walk.folder);
    s_walk.folder = nullptr;
  }
  s_walk.path[0] = '\0';
  s_walk.next = 0;
}

// Next entry of the kept walk, "." and ".." skipped; nullptr at the end.
const dirent *walk_next()
{
  for (const dirent *entry = readdir(s_walk.folder); entry != nullptr; entry = readdir(s_walk.folder))
  {
    if (!fs_probe::dot_entry(entry->d_name))
    {
      return entry;
    }
  }
  return nullptr;
}

// Positions the kept walk on entry `index` of directory `path`: kept when it is already there, else (re)opened and
// advanced from entry 0.  False when `path` is no directory.
bool seek_walk(const char *path, size_t index)
{
  if (s_walk.folder != nullptr && s_walk.next == index && std::strcmp(s_walk.path, path) == 0)
  {
    return true;
  }
  close_walk();
  s_walk.folder = core_fs::open_dir(path);
  if (s_walk.folder == nullptr)
  {
    close_walk();
    return false;
  }
  std::snprintf(s_walk.path, sizeof s_walk.path, "%s", path);
  while (s_walk.next < index)
  {
    if (walk_next() == nullptr)
    {
      break;
    }
    s_walk.next += 1;
  }
  return s_walk.next == index;
}

// Counts one write of `bytes` by the CLU file store in the flash write counter when `ok` (the rename or removal that
// ends the write succeeded); returns `ok` unchanged.  grenton task.
bool note_done(bool ok, size_t bytes)
{
  if (ok)
  {
    flash_writes::note("clu_files", bytes);
  }
  return ok;
}
} // namespace

// See store_path.h: VFS path of `path`, then the checked temp write and rename of espPlatform file_replace.
bool replace_file(const char *path, const void *data, size_t n)
{
  char vfs[file_replace::kPathMax];
  return core_fs::vfs_path(path, vfs, sizeof vfs) &&
         file_replace::write_replace(vfs, data, n) == file_replace::Result::Ok;
}

// Builds "/a/<name><suffix>" or "/m/<name><suffix>" in `dst`.  Returns false when it does not fit
// in `cap` (nothing useful is written then).
bool join_path(char *dst, size_t cap, tftp::Volume volume, const char *name, const char *suffix)
{
  const char *dir = volume == tftp::Volume::M ? clu_volume_owner::kVolumeDirM : clu_volume_owner::kVolumeDirA;
  const size_t dir_n = std::strlen(dir);
  const size_t root_n = dir_n + 1;
  const size_t name_n = name == nullptr ? 0 : std::strlen(name);
  const size_t suffix_n = suffix == nullptr ? 0 : std::strlen(suffix);
  if (root_n + name_n + suffix_n + 1 > cap)
  {
    return false;
  }
  std::memcpy(dst, dir, dir_n);
  dst[dir_n] = '/';
  if (name_n > 0)
  {
    std::memcpy(dst + root_n, name, name_n);
  }
  if (suffix_n > 0)
  {
    std::memcpy(dst + root_n + name_n, suffix, suffix_n);
  }
  dst[root_n + name_n + suffix_n] = '\0';
  return true;
}

// TFTP writer: writes "<name>.tmp" and renames it to the final name on commit, so an aborted
// transfer keeps the old file.
class FileStore::FsWriter final : public tftp::Writer
{
public:
  // `store` gets recount() after a successful commit.
  explicit FsWriter(FileStore *store) : store_(store) {}

  // Opens the temporary file; false when LittleFS refuses.
  bool begin() override
  {
    file_ = LittleFS.open(tmp_, "w");
    bytes_ = 0;
    return static_cast<bool>(file_);
  }

  // Appends one TFTP block; an empty block is accepted when the file is open.
  bool append(const uint8_t *data, size_t len) override
  {
    if (!file_ || len == 0)
    {
      return file_ && len == 0;
    }
    const bool ok = file_.write(data, len) == len;
    bytes_ += ok ? len : 0;
    return ok;
  }

  // Closes the temporary file and gives it the final name; true when the rename succeeded.  A failed commit removes
  // the temporary file itself (tftp::Writer contract), so no .tmp counts against the store.
  bool commit() override
  {
    // A failed close leaves a short temporary file: it never replaces the target (Z-920).
    const bool closed = core_file::close_checked(LittleFS, file_, tmp_);
    // The rename replaces an existing target atomically (lfs_rename, Z-158); esp_littlefs refuses it while the
    // source or the target is open (e.g. a port 24 read of the target), so it can fail.
    const bool ok = closed && LittleFS.rename(tmp_, final_);
    if (!ok)
    {
      LittleFS.remove(tmp_);
      LOGW(kTag, "tftp commit %s failed", final_);
    }
    else
    {
      flash_writes::note("clu_files", bytes_);
    }
    store_->recount();
    return ok;
  }

  // Drops the transfer: closes and removes the temporary file.
  void abort() override
  {
    if (file_)
    {
      file_.close();
    }
    LittleFS.remove(tmp_);
  }

  // Builds the final and temporary path for `name`; false when a path does not fit.
  bool prepare(tftp::Volume volume, const char *name)
  {
    return join_path(final_, sizeof final_, volume, name, nullptr) &&
           join_path(tmp_, sizeof tmp_, volume, name, ".tmp");
  }

private:
  FileStore *store_;
  File file_;
  char final_[kPathCap] = {};
  char tmp_[kPathCap] = {};
  // Bytes appended since begin(), counted as one flash write at a successful commit.
  size_t bytes_ = 0;
};

// `generated` produces the content of generated files; `user` is passed back to it.
FileStore::FileStore(ReadGen generated, void *user) : generated_(generated), user_(user) {}

// Marks the store ready when core_fs has mounted LittleFS (D-25) and the volumes of `identity` are the live ones,
// and counts the bytes of volume a:.  Returns false without a file system or when the volume swap failed; the
// grenton task then works without files.
bool FileStore::mount(const char *identity)
{
  if (mounted_)
  {
    return true;
  }
  // LittleFS is mounted by core_fs::init() in setup() (D-25), never here.
  if (!core_fs::is_mounted() || !apply_volume_owner(identity))
  {
    return false;
  }
  mounted_ = true;
  recount();
  LOGI(kTag, "file store ready, %u bytes used", static_cast<unsigned>(usage_.total()));
  return true;
}

// Switches TFTP access on or off (off while the integration is disabled or the keys change).
void FileStore::set_active(bool on)
{
  active_ = on;
}

// Reads /devices.json into `dst` (NUL-terminated) and sets `size`.  False when the store is not
// mounted, the file is missing, does not fit in `cap` or is read short.
fs_probe::FileRead FileStore::load_devices_json(char *dst, size_t cap, size_t &size)
{
  size = 0;
  if (!mounted_ || dst == nullptr || cap == 0 || !core_fs::present("/devices.json"))
  {
    return fs_probe::FileRead::Missing;
  }
  File file = LittleFS.open("/devices.json", "r");
  if (!file)
  {
    core_fs::note_open_failure("/devices.json", errno);
    return fs_probe::open_outcome(true, false);
  }
  core_fs::note_open_ok();
  const size_t n = file.size();
  if (n + 1 > cap)
  {
    file.close();
    return fs_probe::FileRead::Failed;
  }
  const size_t got = file.read(reinterpret_cast<uint8_t *>(dst), n);
  file.close();
  if (got != n)
  {
    return fs_probe::FileRead::Failed;
  }
  dst[n] = '\0';
  size = n;
  return fs_probe::FileRead::Ok;
}

// Writes /devices.json through a .tmp file renamed over the old one (atomic in LittleFS, Z-158); false on any failure
// (old file kept).
bool FileStore::save_devices_json(const char *json, size_t size)
{
  if (!mounted_ || json == nullptr)
  {
    return false;
  }
  File file = LittleFS.open("/devices.json.tmp", "w");
  if (!file || file.write(reinterpret_cast<const uint8_t *>(json), size) != size)
  {
    if (file)
    {
      file.close();
    }
    LittleFS.remove("/devices.json.tmp");
    return false;
  }
  if (!core_file::close_checked(LittleFS, file, "/devices.json.tmp"))
  {
    LittleFS.remove("/devices.json.tmp");
    return false;
  }
  return note_done(LittleFS.rename("/devices.json.tmp", "/devices.json"), size);
}

// Chunk reader over an open LittleFS file (`ud` is the File).
static size_t file_chunk_read(uint8_t *dst, size_t n, void *ud)
{
  return static_cast<File *>(ud)->read(dst, n);
}

// Chunk writer over an open LittleFS file (`ud` is the File); false on a short write.
static bool file_chunk_write(const uint8_t *data, size_t n, void *ud)
{
  return static_cast<File *>(ud)->write(data, n) == n;
}

// Opens the existing file `path` for reading and streams it to `consume` with its size: Failed when the open fails
// (counted and logged by core_fs, Z-891) or `consume` refuses it.
static fs_probe::FileRead stream_path(const char *path, FileStore::StreamConsumer consume, void *ud)
{
  File file = LittleFS.open(path, "r");
  if (!file)
  {
    core_fs::note_open_failure(path, errno);
    return fs_probe::open_outcome(true, false);
  }
  core_fs::note_open_ok();
  const bool ok = consume(&file_chunk_read, &file, file.size(), ud);
  file.close();
  return ok ? fs_probe::FileRead::Ok : fs_probe::FileRead::Failed;
}

// Streams /user-storage.txt, or its .tmp when only that one exists (a save interrupted before the rename).
fs_probe::FileRead FileStore::read_user_storage(StreamConsumer consume, void *ud)
{
  if (!mounted_ || consume == nullptr)
  {
    return fs_probe::FileRead::Missing;
  }
  const char *path = core_fs::present("/user-storage.txt")       ? "/user-storage.txt"
                     : core_fs::present("/user-storage.txt.tmp") ? "/user-storage.txt.tmp"
                                                                : nullptr;
  return path != nullptr ? stream_path(path, consume, ud) : fs_probe::FileRead::Missing;
}

// The file read_user_storage takes, renamed to /user-storage.bad over an older bad copy.
bool FileStore::keep_bad_user_storage()
{
  if (!mounted_)
  {
    return false;
  }
  const char *path = core_fs::present("/user-storage.txt")       ? "/user-storage.txt"
                     : core_fs::present("/user-storage.txt.tmp") ? "/user-storage.txt.tmp"
                                                                : nullptr;
  if (path == nullptr)
  {
    return false;
  }
  return note_done(LittleFS.rename(path, "/user-storage.bad"), 0);
}

// Writes "/user-storage.txt.tmp" from `produce`, then renames it over the old file (atomic in LittleFS, Z-158;
// read_user_storage still takes a .tmp left alone by an older version).
bool FileStore::write_user_storage(StreamProducer produce, void *ud)
{
  if (!mounted_ || produce == nullptr)
  {
    return false;
  }
  File file = LittleFS.open("/user-storage.txt.tmp", "w");
  if (!file)
  {
    return false;
  }
  const bool produced = produce(&file_chunk_write, &file, ud);
  const size_t bytes = file.size();
  const bool ok = core_file::close_checked(LittleFS, file, "/user-storage.txt.tmp") && produced;
  if (!ok)
  {
    LittleFS.remove("/user-storage.txt.tmp");
    return false;
  }
  return note_done(LittleFS.rename("/user-storage.txt.tmp", "/user-storage.txt"), bytes);
}

// Streams `name` of `volume`, or its temp `tmp_path` when only that one exists (task_loop::pick_temp_file).
fs_probe::FileRead FileStore::read_volume_stream(tftp::Volume volume, const char *name, StreamConsumer consume,
                                                 void *ud, const char *tmp_path)
{
  char path[kPathCap];
  if (!mounted_ || consume == nullptr || !join_path(path, sizeof path, volume, name, nullptr))
  {
    return fs_probe::FileRead::Missing;
  }
  const task_loop::TempPick pick =
      task_loop::pick_temp_file(core_fs::present(path), tmp_path != nullptr && core_fs::present(tmp_path));
  if (pick.remove_temp && !LittleFS.remove(tmp_path))
  {
    LOGW(kTag, "stale temp not removed: %s", tmp_path);
  }
  switch (pick.source)
  {
  case task_loop::TempSource::Main:
    return stream_path(path, consume, ud);
  case task_loop::TempSource::Temp:
    LOGW(kTag, "%s: reading the temp of an interrupted write", name);
    return stream_path(tmp_path, consume, ud);
  default:
    return fs_probe::FileRead::Missing;
  }
}

// Writes `tmp_path` from `produce`, closes it with a check and renames it over `name` of `volume` (atomic in
// LittleFS, Z-158); the usage of the volume is counted again.
bool FileStore::write_volume_replace(tftp::Volume volume, const char *name, const char *tmp_path,
                                     StreamProducer produce, void *ud)
{
  char path[kPathCap];
  if (!mounted_ || produce == nullptr || tmp_path == nullptr || !join_path(path, sizeof path, volume, name, nullptr))
  {
    return false;
  }
  File file = LittleFS.open(tmp_path, "w");
  if (!file)
  {
    return false;
  }
  const bool produced = produce(&file_chunk_write, &file, ud);
  const size_t bytes = file.size();
  const bool ok = core_file::close_checked(LittleFS, file, tmp_path) && produced;
  if (!ok)
  {
    LittleFS.remove(tmp_path);
    return false;
  }
  const bool renamed = note_done(LittleFS.rename(tmp_path, path), bytes);
  recount();
  return renamed;
}

// Appends one CLU log entry with "\r\n" to /a/LOG.TXT (D-24) and adds the bytes written to the usage of
// volume a: and of the log.  The caller
// checks the size limit.  False when the store is not mounted or a write is short.
bool FileStore::append_clu_log(const char *text, size_t len)
{
  if (!mounted_ || (text == nullptr && len != 0))
  {
    return false;
  }
  File file = LittleFS.open(kCluLogPath, "a");
  if (!file)
  {
    return false;
  }
  // CLU dopisuje "\r\n" po każdym wpisie; pusty tekst też jest wpisem (samo "\r\n").
  const size_t text_written = len == 0 ? 0 : file.write(reinterpret_cast<const uint8_t *>(text), len);
  bool ok = text_written == len;
  const size_t end_written = ok ? file.write(reinterpret_cast<const uint8_t *>("\r\n"), 2) : 0;
  ok = ok && end_written == 2;
  file.close();
  if (text_written + end_written > 0)
  {
    flash_writes::note("clu_files", text_written + end_written);
  }
  // LOG.TXT is in volume a:, so the usage TFTP sees counts it; the bytes written are added instead of
  // walking the directory for every line (Z-104).
  usage_.appended(text_written + end_written);
  return ok;
}

// True when /a/LOG.TXT exists.
bool FileStore::clu_log_exists() const
{
  if (!mounted_)
  {
    return false;
  }
  return core_fs::present(kCluLogPath);
}

// Size of /a/LOG.TXT in bytes (0 when missing or not mounted), kept by recount() and the log writes
// (Z-104): no file-system access.
size_t FileStore::clu_log_bytes() const
{
  return mounted_ ? usage_.log_bytes() : 0;
}

// Reads up to `cap` bytes of /a/LOG.TXT from `offset`; returns the bytes read (0 past the end).
std::size_t FileStore::read_clu_log(std::size_t offset, char *dst, std::size_t cap) const
{
  if (!mounted_ || dst == nullptr || cap == 0 || !core_fs::present(kCluLogPath))
  {
    return 0;
  }
  File file = LittleFS.open(kCluLogPath, "r");
  if (!file)
  {
    return 0;
  }
  if (offset >= file.size() || !file.seek(offset))
  {
    file.close();
    return 0;
  }
  const std::size_t got = file.read(reinterpret_cast<uint8_t *>(dst), cap);
  file.close();
  return got;
}

// True while TFTP access is on.
bool FileStore::active() const
{
  return active_;
}

// True when `name` of `volume` is a stored file or an entry stat() could not classify (core_fs::probe, Z-881); no
// file is opened, so neither a reader nor a descriptor is touched.
bool FileStore::file_readable(tftp::Volume volume, const char *name) const
{
  char path[kPathCap];
  if (!mounted_ || !join_path(path, sizeof path, volume, name, nullptr))
  {
    return false;
  }
  const fs_probe::Kind kind = core_fs::probe(path).kind;
  return kind == fs_probe::Kind::File || kind == fs_probe::Kind::Unreadable;
}

// Grenton task read of `name` with its own function-static reader (the TFTP server's reader stays open); nullptr
// when the store is not mounted, the path does not fit or the file cannot be opened.  The caller closes it.
tftp::Reader *FileStore::read_local(tftp::Volume volume, const char *name)
{
  static FsReader storage;
  local_reader_ = &storage;
  local_reader_->close();
  if (!mounted_)
  {
    return nullptr;
  }
  char path[kPathCap];
  if (!join_path(path, sizeof path, volume, name, nullptr))
  {
    return nullptr;
  }
  const FsReader::OpenResult opened = local_reader_->open_path(path);
  if (opened == FsReader::OpenResult::Failed)
  {
    ++read_failures_;
  }
  return opened == FsReader::OpenResult::Opened ? local_reader_ : nullptr;
}

// TFTP read of `name` (TFTP server only): nullptr for CLOUD-PUBLIC.CSR, a file reader otherwise; nullptr when the
// file cannot be served.
tftp::Reader *FileStore::read(tftp::Volume volume, const char *name)
{
  static FsReader storage;
  reader_ = &storage;
  reader_->close();
  // CSR nigdy: OM po błędzie 1 nie wysyła żądania do chmury Grentona.
  // Odczyt LittleFS i tak by się nie udał, a vfs loguje „no permits for creation”.
  if (volume == tftp::Volume::A && name != nullptr && std::strcmp(name, "CLOUD-PUBLIC.CSR") == 0)
  {
    return nullptr;
  }
  if (!mounted_)
  {
    return nullptr;
  }
  char path[kPathCap];
  if (!join_path(path, sizeof path, volume, name, nullptr) ||
      reader_->open_path(path) != FsReader::OpenResult::Opened)
  {
    return nullptr;
  }
  return reader_;
}

// TFTP write of `name`: the single writer slot prepared for that path; nullptr without a file
// system or when the path does not fit.
tftp::Writer *FileStore::write(tftp::Volume volume, const char *name)
{
  if (!mounted_)
  {
    return nullptr;
  }
  static FsWriter slot(this);
  writer_ = &slot;
  if (!writer_->prepare(volume, name))
  {
    return nullptr;
  }
  return writer_;
}

// Bytes used by volumes a: and m: (last recount()).
size_t FileStore::store_bytes() const
{
  return usage_.total();
}

// Size of a stored file in `volume` from stat() (core_fs::probe, no open, Z-881); 0 when it is missing, not a regular
// file, unreadable or the store is not mounted.
size_t FileStore::stored_file_bytes(tftp::Volume volume, const char *name) const
{
  char path[kPathCap];
  if (!mounted_ || !join_path(path, sizeof path, volume, name, nullptr))
  {
    return 0;
  }
  const core_fs::Probe p = core_fs::probe(path);
  return p.kind == fs_probe::Kind::File ? p.size : 0;
}

// Removes every file and subdirectory below `dir` ("/a" or "/m"); returns the number of failures.  One
// entry per pass (removing while a directory is open would skip entries) and one path on the stack: a pass
// walks down through the first entry of every directory to a file (removed) or an empty directory (removed,
// unless it is `dir` itself, which ends the work).  An entry that cannot be removed ends the loop, so it never
// spins on it; more than kRemoveFilesMax entries count as a failure.  A directory below `dir` that cannot be opened
// counts as a failure (the files below it stay).  The watchdog is fed once per removed entry (Z-933); grenton task.
size_t FileStore::remove_dir_files(const char *dir)
{
  supervisor::mark(supervisor::Task::Grenton, supervisor::Stage::GrentonStore);
  for (int i = 0; i < kRemoveFilesMax; ++i)
  {
    supervisor::feed(supervisor::Task::Grenton);
    char path[kPathCap];
    std::snprintf(path, sizeof path, "%s", dir);
    // Descend while the first entry is a directory; `last` is the entry to remove (file or empty directory).
    for (size_t depth = 0; depth < kPathCap; ++depth)
    {
      File here = LittleFS.open(path);
      if (!here)
      {
        if (std::strcmp(path, dir) == 0)
        {
          return 0;
        }
        LOGW(kTag, "open %s failed", path);
        return 1;
      }
      File entry = here.openNextFile();
      if (!entry)
      {
        here.close();
        if (std::strcmp(path, dir) == 0)
        {
          return 0;
        }
        if (!note_done(LittleFS.rmdir(path), 0))
        {
          LOGW(kTag, "rmdir %s failed", path);
          return 1;
        }
        break;
      }
      const bool sub = entry.isDirectory();
      const size_t len = std::strlen(path);
      const int n = std::snprintf(path + len, sizeof path - len, "/%s", entry.name());
      entry.close();
      here.close();
      if (n < 0 || static_cast<size_t>(n) >= sizeof path - len)
      {
        LOGW(kTag, "path below %s too long", dir);
        return 1;
      }
      if (!sub)
      {
        if (!note_done(LittleFS.remove(path), 0))
        {
          LOGW(kTag, "remove %s failed", path);
          return 1;
        }
        break;
      }
    }
  }
  File rest = LittleFS.open(dir);
  File left = rest ? rest.openNextFile() : File();
  const size_t failed = left ? 1 : 0;
  left.close();
  rest.close();
  return failed;
}

// Closes the TFTP reader and drops a TFTP upload.
void FileStore::drop_transfers()
{
  if (reader_ != nullptr)
  {
    reader_->close();
  }
  if (writer_ != nullptr)
  {
    writer_->abort();
  }
}

// Forget: closes the TFTP reader, drops a TFTP upload, removes everything below /a and /m and the Storage boxes,
// recounts.
size_t FileStore::remove_project_files()
{
  if (!mounted_)
  {
    return 0;
  }
  drop_transfers();
  // A running port 24 copy or read keeps its file open; esp_littlefs would refuse to remove it.  The shell exists
  // only with the Lua engine (Z-801).
  if constexpr (board::kFeatures.lua)
  {
    shell_copy_abort();
    shell_close();
  }
  size_t failed = remove_dir_files(clu_volume_owner::kVolumeDirA) + remove_dir_files(clu_volume_owner::kVolumeDirM);
  if (core_fs::present("/user-storage.txt") && !note_done(LittleFS.remove("/user-storage.txt"), 0))
  {
    ++failed;
    LOGW(kTag, "remove /user-storage.txt failed");
  }
  // The old object settings file belongs to the Lua object classes (SETTINGS.USR migration, NEW-13).
  if constexpr (board::kFeatures.lua)
  {
    failed += remove_object_settings_files();
  }
  recount();
  return failed;
}

// Writes `name` of `volume` with `size` bytes through "<name>.tmp" and a rename (EMERGNCY.LUA, Z-106).
// Meant for a file that is missing: the rename then never has to replace a target.  The temporary file
// is removed on a failed write.  False when the store is not mounted or any step fails.
bool FileStore::write_file(tftp::Volume volume, const char *name, const char *data, size_t size)
{
  char final_path[kPathCap];
  char tmp_path[kPathCap];
  // The temp name must fit too: the replace builds it from the final path.
  if (!mounted_ || data == nullptr || !join_path(final_path, sizeof final_path, volume, name, nullptr) ||
      !join_path(tmp_path, sizeof tmp_path, volume, name, file_replace::kTempSuffix))
  {
    return false;
  }
  // A failed step removes the temporary file, so it never counts against the store (Z-920 checked close).
  const bool ok = note_done(replace_file(final_path, data, size), size);
  recount();
  return ok;
}

// Appends `size` bytes to `name` of `volume`, creating it (fopen "ab" of logging_save_lua_error_file).
// False when the store is not mounted or the write is short.
bool FileStore::append_file(tftp::Volume volume, const char *name, const char *data, size_t size)
{
  char path[kPathCap];
  if (!mounted_ || data == nullptr || !join_path(path, sizeof path, volume, name, nullptr))
  {
    return false;
  }
  File file = LittleFS.open(path, "a");
  if (!file)
  {
    return false;
  }
  const bool ok = file.write(reinterpret_cast<const uint8_t *>(data), size) == size;
  file.close();
  recount();
  return ok;
}

// Reads at most `cap - 1` bytes from the start of `name` of `volume` into `dst` and ends them with NUL.
// Returns the bytes read; 0 for a missing file or an unmounted store (`dst` is then "").
size_t FileStore::read_file_head(tftp::Volume volume, const char *name, char *dst, size_t cap) const
{
  if (dst == nullptr || cap == 0)
  {
    return 0;
  }
  dst[0] = '\0';
  char path[kPathCap];
  if (!mounted_ || !join_path(path, sizeof path, volume, name, nullptr) || !core_fs::present(path))
  {
    return 0;
  }
  File file = LittleFS.open(path, "r");
  if (!file)
  {
    return 0;
  }
  const size_t got = file.read(reinterpret_cast<uint8_t *>(dst), cap - 1);
  file.close();
  dst[got] = '\0';
  return got;
}

// Removes `name` of `volume` when it exists (logging_delete_lua_error_file).  True when the file is
// gone afterwards.
bool FileStore::remove_file(tftp::Volume volume, const char *name)
{
  char path[kPathCap];
  if (!mounted_ || !join_path(path, sizeof path, volume, name, nullptr))
  {
    return false;
  }
  if (!core_fs::present(path))
  {
    return true;
  }
  const bool ok = note_done(LittleFS.remove(path), 0);
  recount();
  return ok;
}

// Renames `from` to `to` in `volume`: LittleFS does not replace a target by a rename, so an existing `to` is
// removed first, as Lua_Task does with an old a:\bad_m.lua (dump:445630-445650).  False when the store is
// not mounted, `from` is missing or the rename fails.
bool FileStore::rename_file(tftp::Volume volume, const char *from, const char *to)
{
  char from_path[kPathCap];
  char to_path[kPathCap];
  if (!mounted_ || !join_path(from_path, sizeof from_path, volume, from, nullptr) ||
      !join_path(to_path, sizeof to_path, volume, to, nullptr) || !core_fs::present(from_path))
  {
    return false;
  }
  if (core_fs::present(to_path))
  {
    LittleFS.remove(to_path);
  }
  const bool ok = note_done(LittleFS.rename(from_path, to_path), 0);
  recount();
  return ok;
}

// Entry number `index` of the store directory `dir` of `volume`: the next entry of the kept walk when the shell
// lists in order (one entry per `dir` step, so a listing is O(n) instead of reopening and walking from entry 0 each
// step), else the walk is reopened at `index`.  The walk is closed past the last entry.
bool FileStore::stored_entry(tftp::Volume volume, const char *dir, size_t index, char *name, size_t cap,
                             uint32_t &size, bool &is_dir, int64_t &mtime)
{
  char path[kPathCap];
  if (!mounted_ || !join_path(path, sizeof path, volume, dir, nullptr))
  {
    return false;
  }
  // join_path of "" ends with '/', which LittleFS does not open as the volume directory.
  const size_t len = std::strlen(path);
  if (len > 0 && path[len - 1] == '/')
  {
    path[len - 1] = '\0';
  }
  if (!seek_walk(path, index))
  {
    close_walk();
    return false;
  }
  const dirent *entry = walk_next();
  if (entry == nullptr)
  {
    close_walk();
    return false;
  }
  s_walk.next += 1;
  std::snprintf(name, cap, "%s", entry->d_name);
  // Kind, size and last write time from stat() of "<dir>/<name>"; an entry stat() cannot read is listed as a file of
  // 0 bytes (the listing goes on).
  char entry_path[kPathCap];
  const int n = std::snprintf(entry_path, sizeof entry_path, "%s/%s", s_walk.path, entry->d_name);
  core_fs::Probe p;
  p.kind = fs_probe::Kind::Unreadable;
  if (n > 0 && static_cast<size_t>(n) < sizeof entry_path)
  {
    p = core_fs::probe(entry_path);
  }
  is_dir = p.kind == fs_probe::Kind::Dir;
  size = p.kind == fs_probe::Kind::File ? p.size : 0;
  mtime = p.mtime;
  return true;
}

// Closes the kept directory walk of the shell `dir` job (shell_close(), Lua images only, Z-801).
void FileStore::close_shell_walk()
{
  close_walk();
}

// Counts one refused per-operation file buffer.
void FileStore::note_buffer_no_memory()
{
  s_buffer_no_memory.fetch_add(1, std::memory_order_relaxed);
}

// Refused per-operation file buffers since boot.
uint32_t FileStore::buffer_no_memory()
{
  return s_buffer_no_memory.load(std::memory_order_relaxed);
}

// Builds `name` with the generator into a buffer that lives only for this call and stores it through write_file()
// (temporary file and rename over the old one).
bool FileStore::regenerate(tftp::Volume volume, const char *name)
{
  if (!mounted_ || generated_ == nullptr)
  {
    return false;
  }
  psram::Array<char> buf(static_cast<char *>(psram::allocate(kGeneratedCap, "regenerated_file", kTag)));
  if (!buf)
  {
    note_buffer_no_memory();
    return false;
  }
  size_t n = 0;
  if (!generated_(volume, name, reinterpret_cast<uint8_t *>(buf.get()), kGeneratedCap, n, user_))
  {
    return false;
  }
  return write_file(volume, name, buf.get(), n);
}

// Builds `name`, compares the stored file with it chunk by chunk and writes it only on a difference.
bool FileStore::regenerate_if_changed(tftp::Volume volume, const char *name)
{
  constexpr size_t kChunk = 512;
  char path[kPathCap];
  if (!mounted_ || generated_ == nullptr || !join_path(path, sizeof path, volume, name, nullptr))
  {
    return false;
  }
  // One block (PSRAM first): the new text and, after it, the read chunk of the stored file (not on the task stack).
  psram::Array<char> buf(static_cast<char *>(psram::allocate(kGeneratedCap + kChunk, "regenerated_file", kTag)));
  if (!buf)
  {
    note_buffer_no_memory();
    return false;
  }
  size_t n = 0;
  if (!generated_(volume, name, reinterpret_cast<uint8_t *>(buf.get()), kGeneratedCap, n, user_))
  {
    return false;
  }
  File file = core_fs::present(path) ? LittleFS.open(path, "r") : File();
  const size_t old_n = file ? file.size() : 0;
  bool rewrite = old_n == 0 || old_n > n;
  char *chunk = buf.get() + kGeneratedCap;
  for (size_t at = 0; !rewrite && at < old_n; at += kChunk)
  {
    const size_t want = old_n - at < kChunk ? old_n - at : kChunk;
    rewrite = file.read(reinterpret_cast<uint8_t *>(chunk), want) != want ||
              proto::config_json_needs_rewrite(chunk, want, buf.get() + at, n - at);
  }
  if (file)
  {
    file.close();
  }
  return !rewrite || write_file(volume, name, buf.get(), n);
}

// regenerate() only when the volume has no file `name`.
bool FileStore::regenerate_if_missing(tftp::Volume volume, const char *name)
{
  char path[kPathCap];
  if (!mounted_ || !join_path(path, sizeof path, volume, name, nullptr))
  {
    return false;
  }
  return core_fs::present(path) || regenerate(volume, name);
}

// Stores the label text of `volume` (temporary file and rename); an empty label removes the file.
bool FileStore::save_label(tftp::Volume volume, const char *label)
{
  if (!mounted_)
  {
    return false;
  }
  const char *path = label_path(volume);
  if (label == nullptr || label[0] == '\0')
  {
    return !core_fs::present(path) || LittleFS.remove(path);
  }
  const size_t n = std::strlen(label);
  return note_done(replace_file(path, label, n), n);
}

// Reads the label text of `volume` into `dst` (NUL-terminated); false without a label.
bool FileStore::load_label(tftp::Volume volume, char *dst, size_t cap) const
{
  if (!mounted_ || cap == 0)
  {
    return false;
  }
  File file = LittleFS.open(label_path(volume), "r");
  if (!file)
  {
    return false;
  }
  const size_t n = file.read(reinterpret_cast<uint8_t *>(dst), cap - 1);
  file.close();
  dst[n] = '\0';
  return n > 0;
}

// Sums the sizes of the files in the directory `path` (`len` characters of a buffer of kPathCap) and below it;
// `log` gets the size of LOG.TXT when `top` (the volume directory itself) holds it.  readdir() and stat() only
// (core_fs::open_dir, core_fs::probe): no file is opened, so a full descriptor table cannot cut the sum short
// (Z-881).  The buffer is extended for each entry and cut back after it; the depth is bounded by the path length.
// 0 for a missing directory.
static size_t sum_dir(char *path, size_t len, bool top, size_t &log)
{
  DIR *dir = core_fs::open_dir(path);
  if (dir == nullptr)
  {
    return 0;
  }
  size_t total = 0;
  for (const dirent *entry = readdir(dir); entry != nullptr; entry = readdir(dir))
  {
    if (fs_probe::dot_entry(entry->d_name))
    {
      continue;
    }
    const int n = std::snprintf(path + len, kPathCap - len, "/%s", entry->d_name);
    if (n <= 0 || static_cast<size_t>(n) >= kPathCap - len)
    {
      path[len] = '\0';
      continue;
    }
    const core_fs::Probe p = core_fs::probe(path);
    if (p.kind == fs_probe::Kind::Dir)
    {
      total += sum_dir(path, len + static_cast<size_t>(n), false, log);
    }
    else if (p.kind == fs_probe::Kind::File)
    {
      total += p.size;
      if (top && std::strcmp(entry->d_name, kCluLogName) == 0)
      {
        log = p.size;
      }
    }
    path[len] = '\0';
  }
  closedir(dir);
  return total;
}

// Sums the files of /a and /m (volumes a: and m: both count against the TFTP store limit since 0.2.25) and notes
// the size of a:\LOG.TXT.
void FileStore::recount()
{
  // A changed store invalidates the entry numbers of a kept directory walk.
  close_walk();
  usage_.recounted(0, 0);
  if (!mounted_)
  {
    return;
  }
  size_t log = 0;
  char path[kPathCap];
  std::snprintf(path, sizeof path, "%s", clu_volume_owner::kVolumeDirA);
  const size_t a_total = sum_dir(path, 2, true, log);
  size_t m_log = 0;
  std::snprintf(path, sizeof path, "%s", clu_volume_owner::kVolumeDirM);
  const size_t m_total = sum_dir(path, 2, true, m_log);
  usage_.recounted(a_total, m_total, log);
}

} // namespace grenton
