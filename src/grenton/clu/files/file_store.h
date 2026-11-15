#pragma once

// TFTP files on LittleFS (partition `storage`, D-05): volumes `a:` and `m:` with their subdirectories (names are
// store paths "DIR/NAME" inside a volume, upper case).  The files the CLU writes itself
// (CONFIG.TXT, CONFIG.JSON, DIAGNOSTIC_PACK.JSON, DEBUG.BIN, CLOUD-PUBLIC.CRT) are built by the callback and stored
// by regenerate() when the CLU would write them (F-102); afterwards they are ordinary files.  CLOUD-PUBLIC.CSR is
// always a missing file (P-13).  Volume labels of the shell `format` live next to the volumes.  Grenton task only.

#include "mfs_dirs.h"
#include "tftp_server.h"
#include "volume_usage.h"

#include "fs_probe.h"

#include <cstddef>
#include <type_traits>

#include "bsp/board.h"

namespace grenton
{

class FileStore final : public tftp::Store
{
public:
  using ReadGen = bool (*)(tftp::Volume volume, const char *name, uint8_t *dst, size_t cap, size_t &size, void *user);
  // Chunk reader and writer of the streamed files: copy up to `n` bytes (0 = the end) / append `n` bytes.
  using ChunkRead = size_t (*)(uint8_t *dst, size_t n, void *ud);
  using ChunkWrite = bool (*)(const uint8_t *data, size_t n, void *ud);
  // Consumer of a streamed read (the reader, its user data and the file size) and producer of a streamed write.
  using StreamConsumer = bool (*)(ChunkRead read, void *read_ud, size_t size, void *ud);
  using StreamProducer = bool (*)(ChunkWrite write, void *write_ud, void *ud);

  FileStore(ReadGen generated, void *user);

  // Marks the store ready once core_fs mounted LittleFS, after the volumes of `identity` were made the live ones
  // (apply_volume_owner); false without a file system or when that swap failed.
  bool mount(const char *identity);
  void set_active(bool on);
  // Failed (Z-891): the file exists but did not open, does not fit `cap` or read short; the caller keeps it.
  fs_probe::FileRead load_devices_json(char *dst, size_t cap, size_t &size);
  bool save_devices_json(const char *json, size_t size);
  // Storage boxes in the hidden file /user-storage.txt (the CLU keeps them in its GFS flash area, not on a volume):
  // read_user_storage streams the file (its .tmp when the main file is missing) to `consume`; Missing without a
  // file, Failed when the open or `consume` fails (Z-891).  write_user_storage streams `produce` into
  // "/user-storage.txt.tmp" and renames it over the file; false when a step fails (the old file stays).
  fs_probe::FileRead read_user_storage(StreamConsumer consume, void *ud);
  bool write_user_storage(StreamProducer produce, void *ud);
  // Keeps an unreadable Storage file aside (Z-864, audit A3-03): renames the file read_user_storage would take to
  // "/user-storage.bad", replacing an older bad copy (only the last one is kept); true when it is there.
  bool keep_bad_user_storage();
  // Old object settings file /object-settings.txt (versions 0.2.0-0.2.25, migration NEW-13): its size (0 when
  // neither it nor its .tmp exists), a read of it into `dst` (`cap` > size), and the removal of both files (true when
  // both are gone; remove_object_settings_files, also the SETTINGS.USR temp: the count left, each logged).  Defined
  // with the Lua object classes
  // (src/grenton/script/clu/files/file_store_settings.cpp): call only under `if constexpr (board::kFeatures.lua)`.
  size_t old_object_settings_bytes() const;
  bool load_object_settings(char *dst, size_t cap, size_t &size);
  bool remove_old_object_settings();
  size_t remove_object_settings_files();
  // A file of a volume streamed to `consume` (Missing, or Failed when the open or `consume` fails).  With `tmp_path`
  // (a file replaced by write_volume_replace) the temp is read when only it exists, and a temp left beside the file
  // is removed.
  fs_probe::FileRead read_volume_stream(tftp::Volume volume, const char *name, StreamConsumer consume, void *ud,
                                        const char *tmp_path = nullptr);
  // A file of a volume replaced from `produce`: written to `tmp_path` (outside the volumes, so Object Manager never
  // sees it), closed with a check, then renamed over the file, so a power cut never leaves the only copy truncated.
  // False when the write, close or rename fails (the temp is removed on a failed write).
  bool write_volume_replace(tftp::Volume volume, const char *name, const char *tmp_path, StreamProducer produce,
                            void *ud);
  // CLU log (AddToLog), path /a/LOG.TXT: append adds the text and "\r\n" (the caller checks the store limits);
  // read_clu_log reads a chunk from `offset`, 0 = the end or an error.
  bool append_clu_log(const char *text, size_t len);
  // Forget (docs/grenton.md 5.4): stops a running TFTP transfer and removes every file and directory of volumes
  // a: and m: (scripts, the CLU log, temporary files) and the Storage boxes.  devices.json (the module
  // list of the web page) stays.  Returns the number of files that could not be removed (0 = all).
  size_t remove_project_files();
  // Plain files of a volume for the CLU emergency mode (Z-106): write a missing file through
  // "<name>.tmp" and a rename, append (created when missing), read the first `cap - 1` bytes (NUL
  // added, 0 when missing), remove (true when gone).
  bool write_file(tftp::Volume volume, const char *name, const char *data, size_t size);
  bool append_file(tftp::Volume volume, const char *name, const char *data, size_t size);
  size_t read_file_head(tftp::Volume volume, const char *name, char *dst, size_t cap) const;
  bool remove_file(tftp::Volume volume, const char *name);
  // Gives `from` of `volume` the name `to`, removing an existing `to` first (Lua_Task removes an old
  // a:\bad_m.lua before its rename, D-39).  True when the rename succeeded.
  bool rename_file(tftp::Volume volume, const char *from, const char *to);
  // Port 24 shell (data source and actions of the shell commands, grenton task): its own reader and build buffer, so a
  // shell command never disturbs a TFTP transfer.  shell_list gives entry `index` (file or subdirectory, `is_dir`, the
  // time of its last write `mtime` in Unix seconds, 0 unknown) of directory `dir` ("" the root) of `volume` in
  // directory order; false past the end or without the directory.  shell_dir_exists tells whether `dir` is a
  // directory.  shell_open opens one stored file (closing the previous one; false for a directory) and gives its
  // size; shell_open_built builds `name` with the callback and opens that text instead (`diagnostic_pack`);
  // shell_read copies from `offset` (0 at the end or on error); shell_close closes it.
  bool shell_list(tftp::Volume volume, const char *dir, size_t index, char *name, size_t cap, uint32_t &size,
                  bool &is_dir, int64_t &mtime);
  bool shell_dir_exists(tftp::Volume volume, const char *dir) const;
  bool shell_open(tftp::Volume volume, const char *name, uint32_t &size);
  bool shell_open_built(tftp::Volume volume, const char *name, uint32_t &size);
  size_t shell_read(uint32_t offset, uint8_t *dst, size_t len);
  void shell_close();
  // Builds `name` with the callback and stores it over the old file (temporary file and rename); false when it
  // cannot be built or written.  regenerate_if_missing does it only when the file is absent.  Grenton task.
  bool regenerate(tftp::Volume volume, const char *name);
  bool regenerate_if_missing(tftp::Volume volume, const char *name);
  // create_config_json: builds `name` and stores it only when the stored file is empty or missing or its bytes differ
  // from the new text over the old size (proto::config_json_needs_rewrite; the old file read in 512 B chunks).
  // false when it cannot be built, read or written.  Grenton task.
  bool regenerate_if_changed(tftp::Volume volume, const char *name);
  // Per-operation file buffers that could not be allocated since boot (a built file, the shell copy block, the old
  // Object Settings or Storage text, Z-718): note_buffer_no_memory() counts one, buffer_no_memory() reads the count
  // for the dashboard (`grenton.file_buffer_no_memory`).  Any task (atomic in internal RAM).
  static void note_buffer_no_memory();
  static uint32_t buffer_no_memory();
  // Volume label of `format` (the 11 characters as stored); save with an empty text removes it; load gives false
  // without a label.
  bool save_label(tftp::Volume volume, const char *label);
  bool load_label(tftp::Volume volume, char *dst, size_t cap) const;
  // Port 24 shell writes (grenton task, file_store_shell.cpp).  shell_copy_open opens the source with the shell
  // reader and creates "<dst>.cpt" (refused beyond the store limits); shell_copy_step copies one chunk and returns
  // false when the copy ended (end of the source or a short write: the temporary file then replaces the target);
  // shell_copy_abort drops an unfinished copy.
  enum class ShellCopyOpen : uint8_t
  {
    Ok,
    NoMemory,
    NoSource,
    NoDest,
  };
  ShellCopyOpen shell_copy_open(tftp::Volume src_volume, const char *src, tftp::Volume dst_volume, const char *dst);
  bool shell_copy_step();
  void shell_copy_abort();
  // Removes a stored file; false when it is missing, a directory or cannot be removed.
  bool shell_delete(tftp::Volume volume, const char *name);
  // Renames or moves a file or directory; false when `from` is missing, `to` exists, its directory is missing, or
  // the rename fails.
  bool shell_rename(tftp::Volume volume, const char *from, const char *to);
  // `mkdir`: creates `dir` when its parent exists and the name is free; `rmdir`: removes the empty directory `dir`
  // (never the root).  False when refused.
  bool shell_mkdir(tftp::Volume volume, const char *dir);
  bool shell_rmdir(tftp::Volume volume, const char *dir);
  // `mem`: creates `name` empty (an existing file is truncated); false when it cannot be written or is a directory.
  bool shell_create_empty(tftp::Volume volume, const char *name);
  // Removes every file and directory of the volume (TFTP transfers and a shell copy are dropped first) and stores
  // `label` (empty: none); `free_bytes` gets the free space of the file system.  False when the store is not mounted,
  // an entry stays or the label cannot be stored.
  bool shell_format(tftp::Volume volume, const char *label, uint64_t &free_bytes);
  bool clu_log_exists() const;
  size_t clu_log_bytes() const;
  std::size_t read_clu_log(std::size_t offset, char *dst, std::size_t cap) const;

  // True when `name` of `volume` is present for the CLU decisions (the fopen "r" test of the CLU): a regular file, or
  // an entry stat() could not classify (Unreadable, Z-881: such a file is never treated as missing); false for a
  // missing entry or a directory.  stat() only (core_fs::probe), no file is opened and no reader touched.  False when
  // the store is not mounted or the path does not fit.  Any task that owns the store (grenton task).
  bool file_readable(tftp::Volume volume, const char *name) const;
  // Grenton task's own reader of `name` (never the TFTP server's, so a running download is not cut): nullptr when
  // the file is missing or cannot be opened; a file that exists but did not open counts in read_failures().  The
  // caller closes it before the next call.
  tftp::Reader *read_local(tftp::Volume volume, const char *name);
  // Reads of stored files that failed although the file exists (open or short read, Z-881) since boot: the project
  // load compares it before and after to tell a read error from a missing or broken project.  Grenton task.
  uint32_t read_failures() const
  {
    return read_failures_;
  }
  // Counts a failed read of an existing file outside the readers (a short read of a project file).  Grenton task.
  void note_read_failure()
  {
    ++read_failures_;
  }

  bool active() const override;
  // TFTP server only: reuses (and first closes) the one reader the server holds.
  tftp::Reader *read(tftp::Volume volume, const char *name) override;
  tftp::Writer *write(tftp::Volume volume, const char *name) override;
  size_t store_bytes() const override;
  size_t stored_file_bytes(tftp::Volume volume, const char *name) const override;
  // TFTP request names with directories (tftp::resolve_volume_path): the same test as shell_dir_exists.
  bool dir_exists(tftp::Volume volume, const char *dir) const override;
  // MFS current directory of `volume` for a TFTP name without a separator after the device (P-43): the table the port
  // 24 shell changes with `dir`, `rmdir` and `format`.
  const char *current_dir(tftp::Volume volume) const override
  {
    return mfs_dirs_.dir[static_cast<int>(volume)];
  }
  // The MFS current directories of a: and m:, shared with the port 24 session.  Grenton task.
  mfs::Dirs &mfs_dirs()
  {
    return mfs_dirs_;
  }

private:
  class FsReader;
  class FsWriter;

  // Removes every file and subdirectory below `dir` ("/a" or "/m"); returns the number of failures.
  size_t remove_dir_files(const char *dir);
  void recount();

  // MFS current directories of the two volumes (the file system's own, so they outlive a shell session).
  mfs::Dirs mfs_dirs_{};
  ReadGen generated_ = nullptr;
  void *user_ = nullptr;
  bool mounted_ = false;
  bool active_ = false;
  // read_failures(): grenton task only.
  uint32_t read_failures_ = 0;
  // Bytes of volumes a: and m: (the TFTP store total) and of LOG.TXT (Z-104): set by recount(), adjusted by the
  // log writes.
  task_loop::VolumeUsage usage_;
  // Builds file `name` with the callback into the shell buffer (PSRAM, on demand, released by shell_close()); false
  // when it cannot.
  bool shell_generate(tftp::Volume volume, const char *name, size_t &size);
  // Entry number `index` (file or directory, last write time `mtime`: LittleFS mtime, CONFIG_LITTLEFS_USE_MTIME) of
  // store directory `dir` of `volume` in directory order; false past the end or without the directory.
  bool stored_entry(tftp::Volume volume, const char *dir, size_t index, char *name, size_t cap, uint32_t &size,
                    bool &is_dir, int64_t &mtime);

  // Reader handed to the TFTP server (read()).
  FsReader *reader_ = nullptr;
  // Reader of the grenton task's own reads (read_local()); never given to the TFTP server.
  FsReader *local_reader_ = nullptr;
  FsWriter *writer_ = nullptr;
  // Shell copy in progress (PSRAM block from shell_copy_open to its end, src/grenton/script/shell/
  // file_store_shell.cpp); nullptr without one.
  struct ShellCopy;
  // State of the port 24 shell part: its reader, build buffer and copy.  Only an image with the Lua engine has the
  // shell; elsewhere the member is an empty struct taking no room and the shell code is not built (Z-801).
  struct ShellState
  {
    FsReader *reader = nullptr;
    uint8_t *buf = nullptr;
    ShellCopy *copy = nullptr;
  };
  struct NoShellState
  {
  };
  [[no_unique_address]] std::conditional_t<board::kFeatures.lua, ShellState, NoShellState> shell_;
  // Closes the kept directory walk of the shell `dir` job (shell_close()).
  void close_shell_walk();
  void shell_copy_finish();
  void shell_copy_free();
  // Closes the TFTP reader and drops a TFTP upload (forget, shell format).
  void drop_transfers();
};

} // namespace grenton
