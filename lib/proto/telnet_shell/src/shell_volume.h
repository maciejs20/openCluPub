#pragma once

// Volume label and `dir` attribute rules of the port 24 shell, after the MFS library of the CLU 5.13.02 dump:
//  - MFS_Expand_dotfile (0x959f8): `format <drive:> <label>` stores the label as an 8.3 directory entry name of 11
//    characters: up to 8 characters before a '.', then up to 3 after it, a..z upper-cased, the rest padded with
//    spaces, a first byte 0xE5 stored as 0x05; MFS_Get_volume (0x92cce) gives those 11 bytes back (F-102);
//  - MFS_Compress_nondotfile: the name `dir` shows for an 8.3 entry (base without trailing spaces, then '.' and the
//    extension when it is not blank);
//  - _io_mfs_dir_open (0xe8780): the attribute letters of `dir` build the search attribute ('*' all, 'a' 0x20,
//    'd' 0x10, 'v' 0x08, 's' 0x04, 'h' 0x02, 'r' 0x01; 'u', 'm', 'f' choose the line format);
//  - MFS_Attribute_match (0x95c2c): which entry attributes a search attribute accepts.
// Pure logic, any thread.

#include <cstddef>
#include <cstdint>

namespace telnetshell
{

// Characters of an 8.3 volume label entry (MFS_Get_volume copies 11 and ends them with NUL).
constexpr std::size_t kLabelLen = 11;
// Attribute byte of a volume label entry (MFS_ATTR_VOLUME_NAME).
constexpr std::uint8_t kAttrVolume = 0x08;
// Attribute byte of a subdirectory entry and of its "." and ".." entries (MFS_ATTR_DIR_NAME).
constexpr std::uint8_t kAttrDir = 0x10;
// The other MFS attribute bits matched by a `dir` search (_io_mfs_dir_open: letters a, s, h, r).
constexpr std::uint8_t kAttrArchive = 0x20;
constexpr std::uint8_t kAttrSystem = 0x04;
constexpr std::uint8_t kAttrHidden = 0x02;
constexpr std::uint8_t kAttrReadOnly = 0x01;

// MFS_Expand_dotfile of `text` into `out` (exactly kLabelLen characters and a NUL).
void expand_label(const char *text, char (&out)[kLabelLen + 1]);

// MFS_Compress_nondotfile of an expanded label: the `dir` name of the label entry.
void compress_label(const char (&label)[kLabelLen + 1], char (&out)[kLabelLen + 2]);

// Search attribute of the `dir` attribute letters (_io_mfs_dir_open).
std::uint8_t dir_search_attr(const char *mode);

// MFS_Attribute_match: true when an entry with `attr` is listed by a search for `search`.
bool attr_match(std::uint8_t attr, std::uint8_t search);

} // namespace telnetshell
