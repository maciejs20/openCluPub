// File commands of the port 24 shell that change the store (see shell_file_write_commands.h): `copy`, `del`,
// `format`, `mkdir`, `ren` and `rmdir` with the texts of the CLU 5.13.02 handlers over openClu's file store and its
// directories.  Pure logic, tested natively with a fake data source (test_telnet_shell_cmds).

#include "shell_file_write_commands.h"

#include "shell_file_commands.h"

#include <cstdio>
#include <cstring>

namespace telnetshell
{
namespace
{

constexpr const char *kInvalidParams = "Error, invalid number of parameters\n";
constexpr const char *kNotMounted = "Error, file system not mounted\n";
// Units of BYTE_SIZES (dump:46750).
constexpr const char *kByteSizes[] = {"bytes", "kB", "MB", "GB", "TB"};
// Number of units in kByteSizes.
constexpr std::size_t kByteSizeCount = sizeof kByteSizes / sizeof kByteSizes[0];

// _io_get_dev_for_path + _io_get_fs_by_name: true when `path` (or, without a device part, the current device)
// names an openClu volume.
bool path_volume(const Context &ctx, const char *path, Volume &volume)
{
  char dev[kDeviceMax + 1];
  const char *rest = path;
  const bool in_path = split_device(path, dev, sizeof dev, rest);
  return volume_of(in_path ? dev : ctx.loc.device, volume);
}

// The device name `path` refers to (its own device part or the current device), copied into `out`.
void path_device(const Context &ctx, const char *path, char *out, std::size_t cap)
{
  char dev[kDeviceMax + 1];
  const char *rest = path;
  const bool in_path = split_device(path, dev, sizeof dev, rest);
  std::snprintf(out, cap, "%s", in_path ? dev : ctx.loc.device);
}

// Prints the usage of a command whose argument help is `args` and whose lines follow in `lines` ("%s <args> \n"
// short, "Usage: %s <args>\n" and the lines in full), the common pattern of the MFS shell commands.
void usage(const Output &out, bool short_help, const char *name, const char *args, const char *lines)
{
  if (short_help)
  {
    print(out, "%s %s \n", name, args);
    return;
  }
  print(out, "Usage: %s %s\n", name, args);
  out.put(lines);
}

// Argument count check of the MFS commands: a help request gives the usage; a wrong count gives the error and the
// usage.  True when the command itself runs.
bool check_args(const Context &ctx, int argc, const char **argv, int want, const char *args, const char *lines)
{
  bool short_help = false;
  if (help_request(argc, argv, short_help))
  {
    usage(ctx.out, short_help, argv[0], args, lines);
    return false;
  }
  if (argc != want)
  {
    ctx.out.put(kInvalidParams);
    usage(ctx.out, false, argv[0], args, lines);
    return false;
  }
  return ctx.data != nullptr;
}

// Shell_format after the argument check: the file system by its exact name, "\nFormating...\n", the format with
// the label of MFS_Expand_dotfile when one was given (IO_IOCTL_SET_VOLUME), then IO_IOCTL_GET_VOLUME: the stored
// 11 characters, or nothing without a label (F-102), and the free space; or the error.
void format_run(Context &ctx, const char *drive, const char *label)
{
  Volume volume = Volume::A;
  if (!volume_of(drive, volume))
  {
    print(ctx.out, "Error, file system %s not found\n", drive);
    return;
  }
  ctx.out.put("\nFormating...\n");
  std::uint64_t free_bytes = 0;
  char expanded[kLabelLen + 1] = {};
  if (*label != '\0')
  {
    expand_label(label, expanded);
  }
  if (!ctx.data->format_volume(volume, expanded, free_bytes))
  {
    print(ctx.out, "Error while formatting: 0x%x\n", static_cast<unsigned>(kFormatError));
    return;
  }
  // The format leaves only the root, so the MFS current directory of the volume is the root again.
  if (ctx.mfs != nullptr)
  {
    std::snprintf(ctx.mfs->dir[static_cast<int>(volume)], sizeof ctx.mfs->dir[0], "\\");
  }
  char stored[kLabelLen + 1] = {};
  if (!ctx.data->volume_label(volume, stored))
  {
    stored[0] = '\0';
  }
  print(ctx.out, "Done. Volume name is %s\nFree disk space: ", stored);
  print_disk_size(ctx.out, free_bytes);
}

} // namespace

// The unit loop of Shell_format: strictly above 1024 the value moves to the next unit (1024 stays "1024 bytes").
void print_disk_size(const Output &out, std::uint64_t bytes)
{
  std::size_t unit = 0;
  while (bytes > 1024 && unit + 1 < kByteSizeCount)
  {
    bytes >>= 10;
    unit += 1;
  }
  print(out, "%lu %s\n", static_cast<unsigned long>(static_cast<std::uint32_t>(bytes)), kByteSizes[unit]);
}

// Shell_copy: exactly two arguments; the source must open ("unable to open source file"), the destination must be
// created ("unable to create destination file"); the bytes follow in job steps and nothing is printed on success.
void cmd_copy(Context &ctx, int argc, const char **argv)
{
  if (!check_args(ctx, argc, argv, 3, "<source> <dest>",
                  "   <source> = source file to copy\n   <dest>   = name of new file\n"))
  {
    return;
  }
  Volume src_volume = Volume::A;
  Volume dst_volume = Volume::A;
  char src[kFileNameMax + 1];
  char dst[kFileNameMax + 1];
  if (!resolve_file(argv[1], ctx.loc.device, ctx.loc.dir, src_volume, src, sizeof src))
  {
    ctx.out.put("Error, unable to open source file\n");
    return;
  }
  if (!resolve_file(argv[2], ctx.loc.device, ctx.loc.dir, dst_volume, dst, sizeof dst))
  {
    ctx.out.put("Error, unable to create destination file\n");
    return;
  }
  switch (ctx.data->copy_open(src_volume, src, dst_volume, dst))
  {
  case CopyOpen::NoMemory:
    ctx.out.put("Error, unable to allocate memory for paths\n");
    return;
  case CopyOpen::NoSource:
    ctx.out.put("Error, unable to open source file\n");
    return;
  case CopyOpen::NoDest:
    ctx.out.put("Error, unable to create destination file\n");
    return;
  case CopyOpen::Ok:
    break;
  }
  Job job;
  job.kind = JobKind::Copy;
  ctx.job = job;
}

// One chunk; the provider closes both files and names the target when the copy ends.
void copy_step(Context &ctx)
{
  if (!ctx.data->copy_step())
  {
    ctx.job.kind = JobKind::None;
  }
}

// Shell_del: exactly one argument; the device must be a volume ("file system not mounted"); a missing file, a
// directory or a refused delete prints "Error deleting file %s" with the argument.
void cmd_del(Context &ctx, int argc, const char **argv)
{
  if (!check_args(ctx, argc, argv, 2, "<file>", "   <file> = name of file to delete\n"))
  {
    return;
  }
  Volume volume = Volume::A;
  if (!path_volume(ctx, argv[1], volume))
  {
    ctx.out.put(kNotMounted);
    return;
  }
  char name[kFileNameMax + 1];
  if (!resolve_file(argv[1], ctx.loc.device, ctx.loc.dir, volume, name, sizeof name) ||
      !ctx.data->delete_file(volume, name))
  {
    print(ctx.out, "Error deleting file %s\n", argv[1]);
  }
}

// Shell_format: one or two arguments (drive and an optional label), no question before the format (the CLU asks
// none).  The line shows the label as stored (F-102).
void cmd_format(Context &ctx, int argc, const char **argv)
{
  bool short_help = false;
  bool usage_needed = help_request(argc, argv, short_help);
  if (!usage_needed && (argc < 2 || argc > 3))
  {
    ctx.out.put(kInvalidParams);
    usage_needed = true;
  }
  if (usage_needed)
  {
    if (short_help)
    {
      print(ctx.out, "%s <drive:> [<volume label>]\n", argv[0]);
      return;
    }
    print(ctx.out, "Usage: %s <drive:> [<volume label>]\n", argv[0]);
    ctx.out.put("   <drive:> = specifies the drive name (followed by a colon)\n");
    ctx.out.put("   <volume label>  = specifies the volume label\n");
    return;
  }
  if (ctx.data != nullptr)
  {
    format_run(ctx, argv[1], argc == 3 ? argv[2] : "");
  }
}

// Shell_mkdir (dump:458819): exactly one argument; the device must be a volume ("file system not mounted"); the path
// by _io_rel2abs and IO_IOCTL_CREATE_SUBDIR (MFS_Create_subdir: the parent must exist, the name must be new and
// valid); any failure prints "Error creating directory %s" with the argument.
void cmd_mkdir(Context &ctx, int argc, const char **argv)
{
  if (!check_args(ctx, argc, argv, 2, "<directory>", "   <directory> = name of directory to create\n"))
  {
    return;
  }
  Volume volume = Volume::A;
  if (!path_volume(ctx, argv[1], volume))
  {
    ctx.out.put(kNotMounted);
    return;
  }
  char dir[kFileNameMax + 1];
  if (!resolve_file(argv[1], ctx.loc.device, ctx.loc.dir, volume, dir, sizeof dir) ||
      !ctx.data->make_dir(volume, dir))
  {
    print(ctx.out, "Error creating directory %s\n", argv[1]);
  }
}

namespace
{

// The absolute path of `path` (its device part dropped) after the shell directory `dir`; false when _io_rel2abs fails.
bool abs_of(const char *path, const char *dir, char *out, std::size_t cap)
{
  char dev[kDeviceMax + 1];
  const char *rest = path;
  split_device(path, dev, sizeof dev, rest);
  return rel_to_abs(dir, rest, out, cap);
}

} // namespace

// Shell_rename: exactly two arguments on one device ("rename is possible only within one device"), the device must
// be a volume; both paths by _io_rel2abs; a file or a directory is renamed (MFS_Rename_file checks no directory
// attribute).  A move into another directory must keep the name (MFS_Rename_file 0x937c8..0x9385c: other parent
// cluster and MFS_strcmp of the names different -> 0x3098).  A missing source, an existing target, a missing target
// directory, a new name in another directory or a refused rename print "Error renaming file %s".
void cmd_ren(Context &ctx, int argc, const char **argv)
{
  if (!check_args(ctx, argc, argv, 3, "<oldname> <newname>",
                  "   <oldname> = name of file to change\n   <newname> = new name of file\n"))
  {
    return;
  }
  char dev_old[kDeviceMax + 1];
  char dev_new[kDeviceMax + 1];
  path_device(ctx, argv[1], dev_old, sizeof dev_old);
  path_device(ctx, argv[2], dev_new, sizeof dev_new);
  if (std::strcmp(dev_old, dev_new) != 0)
  {
    ctx.out.put("Error, rename is possible only within one device\n");
    return;
  }
  Volume volume = Volume::A;
  if (!volume_of(dev_new, volume))
  {
    ctx.out.put(kNotMounted);
    return;
  }
  char abs_from[kPathMax + 1];
  char abs_to[kPathMax + 1];
  char from[kFileNameMax + 1];
  char to[kFileNameMax + 1];
  const bool paths = abs_of(argv[1], ctx.loc.dir, abs_from, sizeof abs_from) &&
                     abs_of(argv[2], ctx.loc.dir, abs_to, sizeof abs_to) &&
                     store_path(abs_from, from, sizeof from) && store_path(abs_to, to, sizeof to);
  if (!paths || !rename_target_ok(abs_from, abs_to) || !ctx.data->rename_file(volume, from, to))
  {
    print(ctx.out, "Error renaming file %s\n", argv[1]);
  }
}

// Shell_rmdir (dump:459552): exactly one argument; the device must be a volume; a path that _io_rel2abs cannot build
// prints "Invalid path %s".  Then IO_IOCTL_CHANGE_CURRENT_DIR to the shell directory on that volume and
// IO_IOCTL_REMOVE_SUBDIR: MFS_Remove_subdir (0x927c2) refuses the root, a file, a missing or non-empty directory and
// the MFS current directory (cluster compare 0x92836); a failure prints "Error removing directory %s" with the
// absolute path and its device.
void cmd_rmdir(Context &ctx, int argc, const char **argv)
{
  if (!check_args(ctx, argc, argv, 2, "<directory>", "   <directory> = name of directory to remove\n"))
  {
    return;
  }
  Volume volume = Volume::A;
  if (!path_volume(ctx, argv[1], volume))
  {
    ctx.out.put(kNotMounted);
    return;
  }
  char dev[kDeviceMax + 1];
  const char *rest = argv[1];
  const bool in_path = split_device(argv[1], dev, sizeof dev, rest);
  char abs[kPathMax + 1];
  if (!rel_to_abs(ctx.loc.dir, rest, abs, sizeof abs))
  {
    print(ctx.out, "Invalid path %s\n", argv[1]);
    return;
  }
  mfs_change_dir(ctx, volume);
  char dir[kFileNameMax + 1];
  const bool current = same_path(abs, mfs_dir(ctx, volume));
  if (current || !store_path(abs, dir, sizeof dir) || !ctx.data->remove_dir(volume, dir))
  {
    print(ctx.out, "Error removing directory %s%s\n", in_path ? dev : ctx.loc.device, abs);
  }
}

} // namespace telnetshell
