// Read-only file commands of the port 24 shell (see shell_file_commands.h): `cd`, `dir`, `read` and `hexdump` with
// the texts of the CLU 5.13.02 handlers over the panel file store and its directories.  Pure logic, tested natively
// with a fake data source (test_telnet_shell_cmds).

#include "shell_file_commands.h"

#include "shell_fat_time.h"
#include "shell_volume.h"

#include <cstdio>
#include <cstring>

namespace telnetshell
{
namespace
{

constexpr const char *kInvalidParams = "Error, invalid number of parameters\n";
// Bytes of one `hexdump` line (NELEMS(line) of Shell_hexdump).
constexpr std::size_t kHexLine = 16;

// Seek modes of `read` (IO_SEEK_SET, IO_SEEK_END, IO_SEEK_CUR).
enum class Seek : std::uint8_t
{
  Begin,
  End,
  Current,
};

// Arguments of `read` after the checks of Shell_read.
struct ReadArgs
{
  std::uint32_t count = 0;
  std::int32_t offset = 0;
  Seek seek = Seek::Current;
};

// Copies `src` into `dst` of `cap` bytes (cut to fit).
void copy_text(char *dst, std::size_t cap, const char *src)
{
  std::snprintf(dst, cap, "%s", src);
}

// True when the absolute directory `abs` exists on `volume` (IO_IOCTL_CHECK_DIR_EXIST / CHANGE_CURRENT_DIR).
bool abs_dir_exists(Context &ctx, Volume volume, const char *abs)
{
  char dir[kFileNameMax + 1];
  return store_dir(abs, dir, sizeof dir) && ctx.data->dir_exists(volume, dir);
}

// Shell_cd after the argument check (dump:455791): device lookup ("Device ... not available"), _io_rel2abs of the
// argument after the current directory and IO_IOCTL_CHECK_DIR_EXIST ("Error changing directory"), then the new
// device (when the path named one) and directory as typed.
void change_dir(Context &ctx, const char *arg)
{
  char dev[kDeviceMax + 1];
  const char *rest = arg;
  const bool in_path = split_device(arg, dev, sizeof dev, rest);
  const char *device = in_path ? dev : ctx.loc.device;
  Volume volume = Volume::A;
  if (!volume_of(device, volume))
  {
    print(ctx.out, "Device \"%s\" not available\n", device);
    return;
  }
  char abs[kPathMax + 1];
  if (!rel_to_abs(ctx.loc.dir, rest, abs, sizeof abs) || !abs_dir_exists(ctx, volume, abs))
  {
    print(ctx.out, "Error changing directory %s\n", arg);
    return;
  }
  if (in_path)
  {
    copy_text(ctx.loc.device, sizeof ctx.loc.device, dev);
  }
  copy_text(ctx.loc.dir, sizeof ctx.loc.dir, abs);
}

// Line format of _io_mfs_dir_open (dump:456706): the type starts at 1 (unix) and the letters 'u', 'm' and 'f'
// set 1, 2 (MS-DOS) and 3 (names only).  The attribute letters (shell_volume.h) choose the label entry; the panel
// files carry no attributes and are listed for every search except the volume-only one.
std::uint8_t dir_format(const char *mode)
{
  std::uint8_t type = 1;
  for (const char *p = mode; *p != '\0'; ++p)
  {
    if (*p == 'u')
    {
      type = 1;
    }
    else if (*p == 'm')
    {
      type = 2;
    }
    else if (*p == 'f')
    {
      type = 3;
    }
  }
  return type;
}

// Directory and pattern of a `dir` file spec on the current volume `job.volume`.  MFS drops the device part
// (MFS_Parse_Out_Device_Name, so `dir m:\*.*` lists the current device); MFS_Find_first_file (0x92aaa) refuses an
// empty name (0x3057), so `dir m:` finds nothing.  MFS_Parse_pathname (0x958bc) takes the text up to the last separator
// as the directory (after the MFS current directory, a leading separator: the root) and the rest as the name; when one
// separator ends the text, the name before it is the name ("SUB\" searches SUB in the current directory) and the
// search text after the separator is empty, so MFS_Find_next_slave compares only the 8.3 key of the name
// (MFS_Check_search_string_for_8dot3 of "" is true, MFS_Expand_wildcard, MFS_Wildcard_match); an empty name ("\",
// "SUB\\") is the 11-space key that no entry has.  False when MFS finds nothing that way, or the directory cannot be
// built (".." above the root, an invalid name, too long).
bool dir_target(const char *base, const char *spec, Job &job)
{
  const char *rest = strip_device(spec);
  const std::size_t len = std::strlen(rest);
  if (len == 0)
  {
    return false;
  }
  std::size_t end = len;
  job.short83 = rest[len - 1] == '\\' || rest[len - 1] == '/';
  if (job.short83)
  {
    end = len - 1;
  }
  std::size_t start = end;
  while (start > 0 && rest[start - 1] != '\\' && rest[start - 1] != '/')
  {
    --start;
  }
  const std::size_t name_len = end - start;
  if (name_len == 0 || name_len + 1 > sizeof job.pattern || start > kPathMax)
  {
    return false;
  }
  char dir_part[kPathMax + 1] = {};
  std::memcpy(dir_part, rest, start);
  dir_part[start] = '\0';
  char abs[kPathMax + 1];
  if (!rel_to_abs(base, dir_part, abs, sizeof abs) || !store_dir(abs, job.dir, sizeof job.dir))
  {
    return false;
  }
  std::memcpy(job.pattern, rest + start, name_len);
  job.pattern[name_len] = '\0';
  job.count = job.dir[0] != '\0' ? 2 : 0;
  return true;
}

// True when entry `name` matches the `dir` pattern: the 8.3 key only after a trailing separator, else the wildcard
// match of the panel.
bool dir_name_match(const Job &job, const char *name)
{
  return job.short83 ? match_83(job.pattern, name) : wildcard_match(job.pattern, name);
}

// One line of _io_mfs_dir_read (dump:456807) for an entry of the panel: the FAT date and time of the entry's last
// write (fat_stamp: 00-00-1980 00:00:00 when unknown); the MS-DOS attribute letters are printed in the order
// R H S V D A (the _io_sprintf arguments of 0xe88aa..0xe8930: bit 0 R first, bit 5 A last; real CLU 2026-10-18:
// "      A NAME" for a file): A for a file (archive, set by every write), D for a directory, V for the volume label
// entry; in the unix format 'd' or '-' first (0xe8962), the month name of the CLU table and the day, then the year;
// month 0 prints as an empty "%3s" (the CLU would index before its month table, Z-186).
void dir_line(const Output &out, std::uint8_t type, const FileEntry &e, bool volume_entry)
{
  const FatStamp st = fat_stamp(e.mtime);
  if (type == 2)
  {
    char short83[13];
    short_name(e.name, short83, sizeof short83);
    const bool file = !e.dir && !volume_entry;
    print(out, "%-12.12s %8lu %02d-%02d-%04d %02d:%02d:%02d %c%c%c%c%c%c ", short83,
          static_cast<unsigned long>(e.size), st.month, st.day, st.year, st.hour, st.minute, st.second, ' ', ' ', ' ',
          volume_entry ? 'V' : ' ', e.dir ? 'D' : ' ', file ? 'A' : ' ');
  }
  else if (type == 1)
  {
    print(out, "%cr%c-r%c-r%c-   1 ", e.dir ? 'd' : '-', 'w', 'w', 'w');
    out.put("ftp      ftp  ");
    print(out, "  %10lu ", static_cast<unsigned long>(e.size));
    print(out, "%3s %02d ", month_name(st.month), st.day);
    print(out, " %4d ", st.year);
  }
  print(out, "%s\r\n", e.name);
}

// The volume label entry of `dir`: the first entry of the root after `format` (MFS_Set_volume), listed when the
// search attribute accepts a volume entry (MFS_Attribute_match: the default search, 'v' and '*') and the file spec
// matches its name (F-102); size 0.  A subdirectory has no label entry.
void dir_label(Context &ctx, const Job &job)
{
  char label[kLabelLen + 1] = {};
  if (job.dir[0] != '\0' || !attr_match(kAttrVolume, job.search) || !ctx.data->volume_label(job.volume, label))
  {
    return;
  }
  char name[kLabelLen + 2];
  compress_label(label, name);
  FileEntry e;
  copy_text(e.name, sizeof e.name, name);
  if (dir_name_match(job, e.name))
  {
    dir_line(ctx.out, job.stage, e, true);
  }
}

// Usage of `read` (Shell_read 0xe9af6..0xe9b18).
void read_usage(const Output &out, bool short_help, const char *name)
{
  if (short_help)
  {
    print(out, "%s <filename> <bytes> [<seek_mode>] [<offset>]\n", name);
    return;
  }
  print(out, "Usage: %s <filename> <bytes> [<seek_mode>] [<offset>]\n", name);
  out.put("   <filename>   = filename to display\n");
  out.put("   <bytes>      = number of bytes to read\n");
  out.put("   <seek_mode>  = one of: begin, end or current\n");
  out.put("   <offset>     = seek offset\n");
}

// Argument checks of Shell_read in the CLU order; false (text written) when the usage follows.
bool read_args(const Output &out, int argc, const char **argv, ReadArgs &args)
{
  if (argc < 2 || argc > 5)
  {
    out.put(kInvalidParams);
    return false;
  }
  if (argc >= 3 && !parse_uint32(argv[2], args.count))
  {
    out.put("Error, invalid length\n");
    return false;
  }
  if (argc < 5)
  {
    return true;
  }
  if (std::strcmp(argv[3], "begin") == 0)
  {
    args.seek = Seek::Begin;
  }
  else if (std::strcmp(argv[3], "end") == 0)
  {
    args.seek = Seek::End;
  }
  else if (std::strcmp(argv[3], "current") != 0)
  {
    out.put("Error, invalid seek type\n");
    return false;
  }
  if (!parse_int32(argv[4], args.offset))
  {
    out.put("Error, invalid seek value\n");
    return false;
  }
  return true;
}

// Opens the file of `read`, seeks and starts the stream.  _io_fseek (dump 0x42dc6) fails only for a position before
// the start; MFS_Move_file_pointer (0x917a4) moves a position past the end back to the end and sets EOF, so the CLU
// loop prints no byte.  Otherwise the loop `fputc(fgetc())` until feof or the count: when the file ends before the
// count (or the count is 0) the last fgetc returns EOF, printed as the byte 0xFF, before feof stops the loop
// (MFS_Read 0x91d42 sets EOF only on a short read).
void read_open(Context &ctx, const char *path, const ReadArgs &args)
{
  Volume volume = Volume::A;
  char name[kFileNameMax + 1];
  std::uint32_t size = 0;
  if (!resolve_file(path, ctx.loc.device, ctx.loc.dir, volume, name, sizeof name) ||
      !ctx.data->open_file(volume, name, size))
  {
    print(ctx.out, "Error, unable to open file %s.\n", path);
    return;
  }
  const std::int64_t base = args.seek == Seek::End ? static_cast<std::int64_t>(size) : 0;
  const std::int64_t pos = base + args.offset;
  if (pos < 0)
  {
    ctx.data->close_file();
    print(ctx.out, "Error, unable to seek file %s.\n", path);
    return;
  }
  const bool past_end = pos > static_cast<std::int64_t>(size);
  const std::uint32_t start = past_end ? size : static_cast<std::uint32_t>(pos);
  const std::uint64_t limit = static_cast<std::uint64_t>(start) + args.count;
  const bool to_eof = args.count == 0 || limit > size;
  const std::uint32_t end = to_eof ? size : static_cast<std::uint32_t>(limit);
  print(ctx.out, "Reading from %s:\n", path);
  start_stream(ctx, JobKind::Read, volume, start, end);
  ctx.job.stage = to_eof && !past_end ? 1 : 0;
}

// Appends `text` to `line` at `len` (the line buffer of hexdump_step is sized for the longest line).
void append(char *line, std::size_t &len, const char *text)
{
  const std::size_t n = std::strlen(text);
  std::memcpy(line + len, text, n);
  len += n;
}

} // namespace

// Device part, then _io_rel2abs and the store path (see the header).
bool resolve_file(const char *path, const char *device, const char *dir, Volume &volume, char *name,
                  std::size_t cap)
{
  char dev[kDeviceMax + 1];
  const char *rest = path;
  const bool in_path = split_device(path, dev, sizeof dev, rest);
  if (!volume_of(in_path ? dev : device, volume))
  {
    return false;
  }
  char abs[kPathMax + 1];
  return rel_to_abs(dir, rest, abs, sizeof abs) && store_path(abs, name, cap);
}

// The MFS current directory of `volume` (see the header).
const char *mfs_dir(const Context &ctx, Volume volume)
{
  return ctx.mfs != nullptr ? ctx.mfs->dir[static_cast<int>(volume)] : "\\";
}

// IO_IOCTL_CHANGE_CURRENT_DIR of the shell directory on `volume` (see the header).
bool mfs_change_dir(Context &ctx, Volume volume)
{
  if (!abs_dir_exists(ctx, volume, ctx.loc.dir))
  {
    return false;
  }
  if (ctx.mfs != nullptr)
  {
    copy_text(ctx.mfs->dir[static_cast<int>(volume)], sizeof ctx.mfs->dir[0], ctx.loc.dir);
  }
  return true;
}

// Shell_cd (dump:455791): exactly one argument.
void cmd_cd(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  bool usage = help_request(argc, argv, short_help);
  if (!usage)
  {
    if (argc != 2)
    {
      ctx.out.put(kInvalidParams);
      usage = true;
    }
    else if (ctx.data != nullptr)
    {
      change_dir(ctx, argv[1]);
    }
  }
  if (!usage)
  {
    return;
  }
  if (short_help)
  {
    print(ctx.out, "%s <directory> \n", argv[0]);
    return;
  }
  print(ctx.out, "Usage: %s <directory>\n", argv[0]);
  ctx.out.put("   <directory> = name of directory to change to\n");
}

// Shell_dir (dump:456510): at most two arguments, file spec "*.*" and mode "m" by default; one line per matching
// file (streamed).
void cmd_dir(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  bool usage = help_request(argc, argv, short_help);
  if (!usage && argc > 3)
  {
    ctx.out.put(kInvalidParams);
    usage = true;
  }
  if (usage)
  {
    if (short_help)
    {
      print(ctx.out, "%s [<filespec>] [<attr>]]\n", argv[0]);
      return;
    }
    print(ctx.out, "Usage: %s [<filespec> [<attr>]]\n", argv[0]);
    ctx.out.put("   <filespec>   = files to list\n");
    ctx.out.put("   <attr>       = attributes of files: adhrsv*\n");
    return;
  }
  if (ctx.data == nullptr)
  {
    return;
  }
  // Shell_get_current_filesystem: `dir` always lists the current device; its CURRENT_DIR becomes the MFS current
  // directory first ("Error, directory does not exist." when it is gone).
  Job job;
  if (!volume_of(ctx.loc.device, job.volume))
  {
    ctx.out.put("Error, file system not mounted\n");
    return;
  }
  if (!mfs_change_dir(ctx, job.volume))
  {
    ctx.out.put("Error, directory does not exist.\n");
    return;
  }
  // A directory part that is not a directory finds nothing (MFS find-first fails, the loop ends at once).
  if (!dir_target(mfs_dir(ctx, job.volume), argc >= 2 ? argv[1] : "*.*", job) ||
      (job.dir[0] != '\0' && !ctx.data->dir_exists(job.volume, job.dir)))
  {
    return;
  }
  const char *mode = argc == 3 ? argv[2] : "m";
  job.kind = JobKind::Dir;
  job.stage = dir_format(mode);
  job.search = dir_search_attr(mode);
  dir_label(ctx, job);
  ctx.job = job;
}

// One `dir` step: in a subdirectory first its "." and ".." entries (MFS_Create_subdir 0x925fc writes them as the
// first two entries), then the store entries.  A file is listed for every search except the volume-only one (the
// panel files carry no attributes); a directory (attribute 0x10) when MFS_Attribute_match accepts it.
void dir_step(Context &ctx)
{
  Job &job = ctx.job;
  FileEntry e;
  if (job.pos < job.count)
  {
    copy_text(e.name, sizeof e.name, job.pos == 0 ? "." : "..");
    e.dir = true;
  }
  else if (!ctx.data->list_file(job.volume, job.dir, job.pos - job.count, e))
  {
    job.kind = JobKind::None;
    return;
  }
  job.pos += 1;
  const bool listed = e.dir ? attr_match(kAttrDir, job.search) : job.search != kAttrVolume;
  if (listed && dir_name_match(job, e.name))
  {
    dir_line(ctx.out, job.stage, e, false);
  }
}

// Shell_read (dump:459010): checks, open, seek, "Reading from %s:\n", the bytes (streamed) and "\nDone.\n".
void cmd_read(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  bool usage = help_request(argc, argv, short_help);
  ReadArgs args;
  if (!usage)
  {
    usage = !read_args(ctx.out, argc, argv, args);
  }
  if (usage)
  {
    read_usage(ctx.out, short_help, argv[0]);
    return;
  }
  if (ctx.data != nullptr)
  {
    read_open(ctx, argv[1], args);
  }
}

// Shell_hexdump (dump:460518): fopen of the argument as typed.  _io_fopen (0x14244) needs a device name as the prefix
// of the text ("a:" or "m:", case-sensitive); MFS takes the rest relative to its current directory of that volume
// (a leading separator: the root).  A missing file or a directory prints "Nie mozna otworzyc pliku: %s".
void cmd_hexdump(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help) || argc < 2)
  {
    if (short_help)
    {
      ctx.out.put("hexdump <file>\n");
      return;
    }
    ctx.out.put("Usage:\n");
    ctx.out.put("\thexdump <file> - wyswietl plik w formacie szesnastkowym\n");
    return;
  }
  if (ctx.data == nullptr)
  {
    return;
  }
  Volume volume = Volume::A;
  const char *rest = nullptr;
  if (std::strncmp(argv[1], "a:", 2) == 0 || std::strncmp(argv[1], "m:", 2) == 0)
  {
    volume = argv[1][0] == 'm' ? Volume::M : Volume::A;
    rest = argv[1] + 2;
  }
  char abs[kPathMax + 1];
  char name[kFileNameMax + 1];
  std::uint32_t size = 0;
  const bool ok = rest != nullptr && rel_to_abs(mfs_dir(ctx, volume), rest, abs, sizeof abs) &&
                  store_path(abs, name, sizeof name) && ctx.data->open_file(volume, name, size);
  if (!ok)
  {
    print(ctx.out, "Nie mozna otworzyc pliku: %s\n", argv[1]);
    return;
  }
  Job job;
  job.kind = JobKind::Hexdump;
  job.volume = volume;
  job.end = size;
  ctx.job = job;
}

// Starts a Read or Pack job.
void start_stream(Context &ctx, JobKind kind, Volume volume, std::uint32_t pos, std::uint32_t end)
{
  Job job;
  job.kind = kind;
  job.volume = volume;
  job.pos = pos;
  job.end = end;
  ctx.job = job;
}

// One chunk of kReadChunk bytes at most; a short or empty read ends the stream like the end of the file.
void stream_step(Context &ctx)
{
  Job &job = ctx.job;
  std::uint8_t buf[kReadChunk];
  const std::uint32_t left = job.end - job.pos;
  const std::size_t want = left < kReadChunk ? left : kReadChunk;
  const std::size_t got = want > 0 ? ctx.data->read_file(job.pos, buf, want) : 0;
  if (got > 0)
  {
    ctx.out.put(std::string_view(reinterpret_cast<const char *>(buf), got));
    job.pos += static_cast<std::uint32_t>(got);
  }
  if (got == 0 || got < want || job.pos >= job.end)
  {
    // The EOF of the last fgetc of Shell_read, printed by fputc as one byte 0xFF (see read_open).
    if (job.kind == JobKind::Read && job.stage == 1 && got == want)
    {
      ctx.out.put(std::string_view("\xff", 1));
    }
    ctx.out.put(job.kind == JobKind::Read ? "\nDone.\n" : " \n");
    ctx.data->close_file();
    job.kind = JobKind::None;
  }
}

// One line of Shell_hexdump: "%08x  " of the offset, "%02x " per byte with an extra space before the ninth, at the
// end of the data a space, "   " per missing byte, the printable characters (0x20..0x7e, else '.') and "\n".  A
// full line continues the loop, so a file of a multiple of 16 bytes ends with a line of the offset and blanks.
void hexdump_step(Context &ctx)
{
  Job &job = ctx.job;
  std::uint8_t bytes[kHexLine];
  const std::uint32_t left = job.end - job.pos;
  const std::size_t want = left < kHexLine ? left : kHexLine;
  const std::size_t got = want > 0 ? ctx.data->read_file(job.pos, bytes, want) : 0;
  // 10 offset + 1 separator + 48 hex + 1 space + 48 padding + 16 characters + 1 line end.
  char line[136];
  std::size_t len = 0;
  std::size_t i = 0;
  for (; i < kHexLine; ++i)
  {
    char cell[12];
    if (i == 0)
    {
      std::snprintf(cell, sizeof cell, "%08x  ", static_cast<unsigned>(job.pos));
      append(line, len, cell);
    }
    else if (i == 8)
    {
      append(line, len, " ");
    }
    if (i >= got)
    {
      break;
    }
    std::snprintf(cell, sizeof cell, "%02x ", static_cast<unsigned>(bytes[i]));
    append(line, len, cell);
  }
  append(line, len, " ");
  for (std::size_t j = kHexLine; j > i; --j)
  {
    append(line, len, "   ");
  }
  for (std::size_t j = 0; j < i; ++j)
  {
    line[len++] = bytes[j] >= 0x20 && bytes[j] < 0x7f ? static_cast<char>(bytes[j]) : '.';
  }
  line[len++] = '\n';
  ctx.out.put(std::string_view(line, len));
  job.pos += static_cast<std::uint32_t>(i);
  if (i != kHexLine)
  {
    ctx.data->close_file();
    job.kind = JobKind::None;
  }
}

} // namespace telnetshell
