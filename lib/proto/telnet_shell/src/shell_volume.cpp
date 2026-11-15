// Volume label and `dir` attribute rules of the port 24 shell (see shell_volume.h).  Pure logic, tested natively
// (test_telnet_shell_cmds).

#include "shell_volume.h"

#include <cstring>

namespace telnetshell
{
namespace
{

// Characters of the base and the extension of an 8.3 name.
constexpr std::size_t kBaseLen = 8;
constexpr std::size_t kExtLen = 3;
// Search attributes of MFS (MFS_SEARCH_ANY, MFS_SEARCH_EXCLUSIVE, MFS_SEARCH_LFN, MFS_SEARCH_SUBDIR).
constexpr std::uint8_t kSearchAny = 0x80;
constexpr std::uint8_t kSearchExclusive = 0x40;
constexpr std::uint8_t kSearchLfn = 0x0f;
constexpr std::uint8_t kSearchSubdir = 0x10;
// First name byte of a deleted entry and the value MFS stores instead.
constexpr unsigned char kDeletedMark = 0xe5;
constexpr char kDeletedEscape = 0x05;

// a..z upper-cased, any other byte kept (the AND with ~0x20 of MFS_Expand_dotfile).
char upper(char c)
{
  return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

// Copies up to `n` characters of `src` that are not NUL or '.' into `dst`, upper-cased, and pads with spaces;
// returns the position after the characters taken.
const char *expand_part(const char *src, char *dst, std::size_t n)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (*src != '\0' && *src != '.')
    {
      dst[i] = upper(*src);
      ++src;
    }
    else
    {
      dst[i] = ' ';
    }
  }
  return src;
}

// Length of `s` of `n` characters without its trailing spaces.
std::size_t trimmed(const char *s, std::size_t n)
{
  while (n > 0 && s[n - 1] == ' ')
  {
    --n;
  }
  return n;
}

} // namespace

// MFS_Expand_dotfile: a name starting with '.' keeps it and takes 10 more characters to the end or the 11th;
// otherwise 8 characters of the base, one '.' skipped, 3 of the extension (0x95a3e..0x95ab4).
void expand_label(const char *text, char (&out)[kLabelLen + 1])
{
  const char *src = text != nullptr ? text : "";
  if (*src == '.')
  {
    out[0] = '.';
    ++src;
    for (std::size_t i = 1; i < kLabelLen; ++i)
    {
      out[i] = *src != '\0' ? upper(*src++) : ' ';
    }
  }
  else
  {
    src = expand_part(src, out, kBaseLen);
    if (*src == '.')
    {
      ++src;
    }
    expand_part(src, out + kBaseLen, kExtLen);
  }
  if (static_cast<unsigned char>(out[0]) == kDeletedMark)
  {
    out[0] = kDeletedEscape;
  }
  out[kLabelLen] = '\0';
}

// The base without trailing spaces, then '.' and the extension without trailing spaces when that is not empty.
void compress_label(const char (&label)[kLabelLen + 1], char (&out)[kLabelLen + 2])
{
  const std::size_t base = trimmed(label, kBaseLen);
  const std::size_t ext = trimmed(label + kBaseLen, kExtLen);
  std::size_t n = 0;
  std::memcpy(out, label, base);
  n += base;
  if (ext > 0)
  {
    out[n++] = '.';
    std::memcpy(out + n, label + kBaseLen, ext);
    n += ext;
  }
  out[n] = '\0';
}

// The attribute letters of _io_mfs_dir_open: '*' sets the "any" search, the others add their bit; the format
// letters and any other character change nothing here.
std::uint8_t dir_search_attr(const char *mode)
{
  std::uint8_t search = 0;
  for (const char *p = mode != nullptr ? mode : ""; *p != '\0'; ++p)
  {
    switch (*p)
    {
    case '*':
      search = kSearchAny;
      break;
    case 'a':
      search |= kAttrArchive;
      break;
    case 'd':
      search |= kAttrDir;
      break;
    case 'v':
      search |= kAttrVolume;
      break;
    case 's':
      search |= kAttrSystem;
      break;
    case 'h':
      search |= kAttrHidden;
      break;
    case 'r':
      search |= kAttrReadOnly;
      break;
    default:
      break;
    }
  }
  return search;
}

// MFS_Attribute_match in the order of the assembly: any; exactly LFN; exactly volume; exclusive (equal without the
// flag); normal (no hidden or system bit); subdirectory (directory without hidden or system); otherwise the entry
// bits must lie within the search bits (the volume bit excluded by the mask 0x37).
bool attr_match(std::uint8_t attr, std::uint8_t search)
{
  if ((search & kSearchAny) != 0)
  {
    return true;
  }
  if (search == kSearchLfn)
  {
    return attr == kSearchLfn;
  }
  if (search == kAttrVolume)
  {
    return attr == kAttrVolume;
  }
  if ((search & kSearchExclusive) != 0)
  {
    return attr == (search & static_cast<std::uint8_t>(~kSearchExclusive));
  }
  if (search == 0)
  {
    return (attr & 0x06) == 0;
  }
  if (search == kSearchSubdir)
  {
    return (attr & 0x16) == kSearchSubdir;
  }
  return ((search & 0x37) | attr) == search;
}

} // namespace telnetshell
