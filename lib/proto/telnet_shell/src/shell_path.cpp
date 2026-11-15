// Path rules of the port 24 shell file commands (see shell_path.h): device split, relative-to-absolute path, the
// panel volumes, store paths, wildcard matching and the 8.3 column of `dir`.  Pure logic, tested natively
// (test_telnet_shell_cmds).

#include "shell_path.h"

#include <cstring>

#include "mfs_name.h"

namespace telnetshell
{
namespace
{

// Upper case of an ASCII letter; other characters unchanged.
char upper(char c)
{
  return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
}

// True for a path separator of _io_rel2abs.
bool is_sep(char c)
{
  return c == '\\' || c == '/';
}

// A character of the device scan of _io_get_dev_for_path: printable and not a space (0x8ae5e..0x8ae96).
bool device_char(char c)
{
  return c > ' ' && c < 0x7f;
}

// Removes the last component of the absolute path `out` (length `len`); false at the root (_io_rel2abs 0x8afc6:
// error 12).
bool pop_component(char *out, std::size_t &len)
{
  if (len <= 1)
  {
    return false;
  }
  while (len > 1 && out[len - 1] != '\\')
  {
    len -= 1;
  }
  if (len > 1)
  {
    len -= 1;
  }
  out[len] = '\0';
  return true;
}

// Adds the component `comp` of `n` characters to the absolute path `out` (length `len`) by the rules of _io_rel2abs:
// empty components and components starting with '.' are skipped, except those starting with "..", which remove the
// last component.  False when ".." is used at the root or the result does not fit `cap`.
bool push_component(char *out, std::size_t &len, std::size_t cap, const char *comp, std::size_t n)
{
  if (n == 0)
  {
    return true;
  }
  if (comp[0] == '.')
  {
    return n < 2 || comp[1] != '.' || pop_component(out, len);
  }
  const std::size_t sep = len > 1 ? 1 : 0;
  if (len + sep + n + 1 > cap)
  {
    return false;
  }
  if (sep != 0)
  {
    out[len++] = '\\';
  }
  std::memcpy(out + len, comp, n);
  len += n;
  out[len] = '\0';
  return true;
}

// Appends every component of `path` (separated by '\' or '/') to `out`; false when a component fails.
bool push_all(char *out, std::size_t &len, std::size_t cap, const char *path)
{
  const char *p = path;
  while (*p != '\0')
  {
    while (is_sep(*p))
    {
      ++p;
    }
    const char *start = p;
    while (*p != '\0' && !is_sep(*p))
    {
      ++p;
    }
    if (!push_component(out, len, cap, start, static_cast<std::size_t>(p - start)))
    {
      return false;
    }
  }
  return true;
}

// Character allowed in an 8.3 name; others become '_' in an alias.
bool short_char(char c)
{
  if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
  {
    return true;
  }
  return c != '\0' && std::strchr("!#$%&'()-@^_`{}~", c) != nullptr;
}

// True when `name` already is a valid 8.3 name (base 1..8, at most one dot, extension up to 3, allowed characters).
bool fits_83(const char *name)
{
  const char *dot = std::strchr(name, '.');
  const std::size_t base = dot != nullptr ? static_cast<std::size_t>(dot - name) : std::strlen(name);
  const std::size_t ext = dot != nullptr ? std::strlen(dot + 1) : 0;
  if (base == 0 || base > 8 || ext > 3 || (dot != nullptr && std::strchr(dot + 1, '.') != nullptr))
  {
    return false;
  }
  for (const char *p = name; *p != '\0'; ++p)
  {
    if (p != dot && !short_char(upper(*p)))
    {
      return false;
    }
  }
  return true;
}

// Appends up to `max` alias characters of [from, to) to `out` at `len` (dots and spaces dropped, others mapped).
void append_alias(char *out, std::size_t &len, const char *from, const char *to, std::size_t max)
{
  std::size_t taken = 0;
  for (const char *p = from; p < to && taken < max; ++p)
  {
    if (*p == '.' || *p == ' ')
    {
      continue;
    }
    const char c = upper(*p);
    out[len++] = short_char(c) ? c : '_';
    taken += 1;
  }
}

} // namespace

// _io_get_dev_for_path: a run of printable characters (no space) ending with ':' that a separator follows.
bool split_device(const char *path, char *device, std::size_t cap, const char *&rest)
{
  device[0] = '\0';
  rest = path;
  std::size_t n = 0;
  while (device_char(path[n]) && path[n] != ':')
  {
    ++n;
  }
  if (path[n] != ':' || !is_sep(path[n + 1]))
  {
    return false;
  }
  n += 1;
  rest = path + n;
  // A device name longer than the buffer keeps its first characters: it never names a volume of the panel.
  if (n > cap - 1)
  {
    n = cap - 1;
  }
  std::memcpy(device, path, n);
  device[n] = '\0';
  return true;
}

// MFS_Parse_Out_Device_Name: everything up to and including the first ':' goes.
const char *strip_device(const char *path)
{
  const char *colon = std::strchr(path, ':');
  return colon != nullptr ? colon + 1 : path;
}

// _io_rel2abs: start from the root for a leading separator, else from `cur_dir`, then add the components of `rel`.
bool rel_to_abs(const char *cur_dir, const char *rel, char *out, std::size_t cap)
{
  if (cap < 2)
  {
    return false;
  }
  out[0] = '\\';
  out[1] = '\0';
  std::size_t len = 1;
  if (!is_sep(rel[0]) && !push_all(out, len, cap, cur_dir))
  {
    return false;
  }
  return push_all(out, len, cap, rel);
}

// The two volumes of the panel store.
bool volume_of(const char *device, Volume &volume)
{
  if (std::strcmp(device, "a:") == 0)
  {
    volume = Volume::A;
    return true;
  }
  if (std::strcmp(device, "m:") == 0)
  {
    volume = Volume::M;
    return true;
  }
  return false;
}

// "\A\b" gives "A/B"; every name is checked and upper-cased, the separators become '/'.
bool store_dir(const char *abs_dir, char *out, std::size_t cap)
{
  if (cap == 0 || abs_dir[0] != '\\')
  {
    return false;
  }
  std::size_t n = 0;
  for (const char *p = abs_dir + 1; *p != '\0'; ++p)
  {
    if (*p != '\\' && !mfs::lfn_char(*p))
    {
      return false;
    }
    if (n + 1 >= cap)
    {
      return false;
    }
    out[n++] = *p == '\\' ? '/' : upper(*p);
  }
  out[n] = '\0';
  return true;
}

// A store path of a file: not the root.
bool store_path(const char *abs_path, char *out, std::size_t cap)
{
  return abs_path[0] == '\\' && abs_path[1] != '\0' && store_dir(abs_path, out, cap);
}

// Case-insensitive comparison of two absolute paths.
bool same_path(const char *a, const char *b)
{
  while (*a != '\0' && upper(*a) == upper(*b))
  {
    ++a;
    ++b;
  }
  return upper(*a) == upper(*b);
}

// Iterative glob with one backtrack point for the last '*'.
bool wildcard_match(const char *pattern, const char *name)
{
  if (std::strcmp(pattern, "*.*") == 0)
  {
    return true;
  }
  const char *p = pattern;
  const char *n = name;
  const char *star = nullptr;
  const char *resume = nullptr;
  while (*n != '\0')
  {
    if (*p == '*')
    {
      star = p++;
      resume = n;
    }
    else if (*p != '\0' && (*p == '?' || upper(*p) == upper(*n)))
    {
      ++p;
      ++n;
    }
    else if (star != nullptr)
    {
      p = star + 1;
      n = ++resume;
    }
    else
    {
      return false;
    }
  }
  while (*p == '*')
  {
    ++p;
  }
  return *p == '\0';
}

// "." and "..", an 8.3 name as is, or BASE6~1.EXT.
void short_name(const char *name, char *out, std::size_t cap)
{
  if (cap < 13)
  {
    if (cap > 0)
    {
      out[0] = '\0';
    }
    return;
  }
  if (std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0 || fits_83(name))
  {
    std::size_t i = 0;
    for (; name[i] != '\0'; ++i)
    {
      out[i] = upper(name[i]);
    }
    out[i] = '\0';
    return;
  }
  const char *dot = std::strrchr(name, '.');
  const char *base_end = dot != nullptr ? dot : name + std::strlen(name);
  std::size_t len = 0;
  append_alias(out, len, name, base_end, 6);
  out[len++] = '~';
  out[len++] = '1';
  if (dot != nullptr && dot[1] != '\0')
  {
    out[len++] = '.';
    append_alias(out, len, dot + 1, dot + std::strlen(dot), 3);
  }
  out[len] = '\0';
}

namespace
{

// One part (8 base or 3 extension bytes) of MFS_Expand_wildcard: '*' gives '?' without consuming it, '.' or the end
// gives ' ' without consuming it, a lower-case letter its upper case.  `src` moves past the consumed characters.
void expand_part(const char *&src, char *out, std::size_t n)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    char c = *src;
    if (c == '*')
    {
      c = '?';
    }
    else if (c == '.' || c == '\0')
    {
      c = ' ';
    }
    else
    {
      c = c >= 'a' && c <= 'z' ? static_cast<char>(c & ~0x20) : c;
      ++src;
    }
    out[i] = c;
  }
}

// The last name of the absolute path `path` and the length of its parent part (up to the last separator).
const char *last_name(const char *path, std::size_t &parent_len)
{
  const char *name = path;
  for (const char *p = path; *p != '\0'; ++p)
  {
    if (is_sep(*p))
    {
      name = p + 1;
    }
  }
  parent_len = static_cast<std::size_t>(name - path);
  return name;
}

} // namespace

// 8 base characters, then skip to the first '.', past it, and 3 extension characters.
void expand_83(const char *name, char (&out)[11])
{
  const char *src = name;
  expand_part(src, out, 8);
  while (*src != '\0' && *src != '.')
  {
    ++src;
  }
  if (*src == '.')
  {
    ++src;
  }
  expand_part(src, out + 8, 3);
}

// The entry's short name split at its dot into 8 + 3 space-padded bytes ("." and ".." keep their dots in the base).
bool match_83(const char *pattern, const char *entry_name)
{
  char key[11];
  expand_83(pattern, key);
  char short83[13];
  short_name(entry_name, short83, sizeof short83);
  char entry[11];
  std::memset(entry, ' ', sizeof entry);
  const bool dots = std::strcmp(short83, ".") == 0 || std::strcmp(short83, "..") == 0;
  const char *dot = dots ? nullptr : std::strchr(short83, '.');
  const std::size_t base = dot != nullptr ? static_cast<std::size_t>(dot - short83) : std::strlen(short83);
  std::memcpy(entry, short83, base < 8 ? base : 8);
  if (dot != nullptr)
  {
    const std::size_t ext = std::strlen(dot + 1);
    std::memcpy(entry + 8, dot + 1, ext < 3 ? ext : 3);
  }
  for (std::size_t i = 0; i < sizeof key; ++i)
  {
    if (key[i] != entry[i] && key[i] != '?')
    {
      return false;
    }
  }
  return true;
}

// Same parent directory (without case), or the same last name (with case).
bool rename_target_ok(const char *from, const char *to)
{
  std::size_t from_parent = 0;
  std::size_t to_parent = 0;
  const char *from_name = last_name(from, from_parent);
  const char *to_name = last_name(to, to_parent);
  bool same_parent = from_parent == to_parent;
  for (std::size_t i = 0; same_parent && i < from_parent; ++i)
  {
    same_parent = upper(from[i]) == upper(to[i]) || (is_sep(from[i]) && is_sep(to[i]));
  }
  return same_parent || std::strcmp(from_name, to_name) == 0;
}

// Names of ??ipcfg_states (dump 0x83cdc) for the states the panel reports.
const char *bind_name(BindState state)
{
  switch (state)
  {
  case BindState::Init:
    return "init";
  case BindState::Unbound:
    return "unbound";
  case BindState::StaticIp:
    return "staticip";
  case BindState::DhcpNoAuto:
    return "dhcpnoauto";
  case BindState::Dhcp:
    return "dhcp";
  }
  return "init";
}

} // namespace telnetshell
