#pragma once

// Path rules of the port 24 shell file commands (cd, dir, read, hexdump, copy, del, ren, mkdir, rmdir): the device
// part of a path, the relative-to-absolute step, the volumes of openClu's store, the store path of an absolute path,
// wildcard matching and the 8.3 name column of `dir`.  Pure functions, any thread.
//
// CLU sources (dump of 5.13.02):
//  - _io_get_dev_for_path (0x8ae48): the path names a device only when a run of printable characters other than
//    space ends with ':' that is followed by '\' or '/' ("m:\X"); otherwise ("m:", "m:X") the current device is used
//    and the whole text is the path;
//  - _io_rel2abs (0x8aeec): a path that does not start with '\' or '/' is taken after the current directory; empty
//    components are skipped, a component starting with ".." removes the last one and fails at the root (error 12),
//    any other component starting with '.' is skipped; a result that does not fit the buffer fails;
//  - _io_get_fs_by_name (0x8acc0): the device names compare with strcmp (case-sensitive);
//  - MFS_Parse_Out_Device_Name (0x8f91e): the MFS functions drop everything up to the first ':' of a path;
//  - _io_fopen (0x14244): a device whose name is a prefix of the path text opens it (case-sensitive), the rest goes
//    to MFS relative to its current directory (IO_IOCTL_CHANGE_CURRENT_DIR of `dir` and `rmdir`).
// openClu facts: the store keeps a: and m: as the LittleFS directories /a and /m (D-05) with real subdirectories and
// keeps every name in upper case (MFS compares names without case); a store path ("DIR/NAME") never leaves its
// volume, because the absolute path never goes above the root and a name never holds a separator or a device.

#include "mfs_dirs.h"
#include "shell_data.h"

#include <cstddef>

namespace telnetshell
{

// Longest device name kept ("a:"; longer typed names are compared after truncation and never match).
constexpr std::size_t kDeviceMax = 7;
// Longest absolute directory or path kept (a command line holds 79 characters; lib/proto/proto_mfs_name mfs_dirs.h).
constexpr std::size_t kPathMax = mfs::kPathMax;

// Current device and directory of a session; starts at "a:" and "\".  The directory keeps the case as typed (the CLU
// stores the _io_rel2abs text in CURRENT_DIR).
struct Location
{
  char device[kDeviceMax + 1] = "a:";
  char dir[kPathMax + 1] = "\\";
};

// The MFS current directory of each volume (index Volume): set by `dir` and `rmdir` through
// IO_IOCTL_CHANGE_CURRENT_DIR, reset to the root by `format`; `hexdump` opens a path without a leading separator
// relative to it.  It belongs to the file system, so it outlives a session; the type lives in lib/proto/proto_mfs_name
// (mfs_dirs.h) because the file store keeps it on every board.
using MfsDirs = mfs::Dirs;

// _io_get_dev_for_path: copies the device part of `path` (up to and including the ':' that is followed by a
// separator) into `device`; `rest` points after the ':'.  Without such a device `device` is empty and `rest` is
// `path`.  Returns true when the path names a device.
bool split_device(const char *path, char *device, std::size_t cap, const char *&rest);

// MFS_Parse_Out_Device_Name: the text after the first ':' of `path`, or `path` without one.
const char *strip_device(const char *path);

// _io_rel2abs: the absolute directory path ("\" or "\NAME\...") of `rel` taken from `cur_dir`; a leading '\' or
// '/' starts from the root.  False when ".." goes above the root or the result does not fit `cap`.
bool rel_to_abs(const char *cur_dir, const char *rel, char *out, std::size_t cap);

// Volume of a device name of openClu's store: "a:" and "m:".  False for any other name.
bool volume_of(const char *device, Volume &volume);

// Store path of an absolute directory: "\" gives "", "\A\b" gives "A/B" (upper case, '/' between names).  False
// when a name holds a character MFS refuses (control characters and "*/:<>?\|), or the result does not fit `cap`.
bool store_dir(const char *abs_dir, char *out, std::size_t cap);

// Store path of an absolute file path: like store_dir(), but false for the root itself.
bool store_path(const char *abs_path, char *out, std::size_t cap);

// True when the absolute paths `a` and `b` name the same entry (MFS compares names without case).
bool same_path(const char *a, const char *b);

// True when `name` matches `pattern` ignoring case: '*' any run, '?' one character; "*.*" matches every name.
bool wildcard_match(const char *pattern, const char *name);

// The 8.3 name of the `dir` short-name column: "." and ".." and a name that fits 8.3 stay; a longer one becomes the
// first six characters of its base, "~1" and the first three of its extension (hypothesis: the alias number is
// always 1).  `out` must hold 13 bytes.
void short_name(const char *name, char *out, std::size_t cap);

// MFS_Expand_wildcard (0x9597c): the 11-byte 8.3 search key of `name` - up to 8 characters of the base, then up to
// 3 of the extension after the first '.'; '*' fills the rest of its part with '?' (and stays), '.' or the end pads
// with spaces, a..z become upper case.  `out` gets 11 bytes, no NUL.
void expand_83(const char *name, char (&out)[11]);

// MFS_Wildcard_match (0x95958) of the key of `pattern` (expand_83) against the 8.3 name of an entry (short_name(),
// space-padded to 8 + 3): every byte equal or '?' in the key.
bool match_83(const char *pattern, const char *entry_name);

// MFS_Rename_file (0x9369a): a move into another directory keeps the name.  True when the parents of the absolute
// paths `from` and `to` are the same directory (compared without case, like the MFS clusters) or the last names are
// equal (MFS_strcmp 0x95ccc, case-sensitive on the typed text); otherwise the CLU fails with 0x3098 (0x9385c).
bool rename_target_ok(const char *from, const char *to);

// The ipcfg name of a binding state ("init", "unbound", "staticip", "dhcp").
const char *bind_name(BindState state);

} // namespace telnetshell
