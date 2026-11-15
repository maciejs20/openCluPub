#pragma once

// FAT date and time of a port 24 `dir` line (0.5.1, real-CLU comparison AC-8.2): the panel keeps the LittleFS time
// of the last write (Unix seconds); the CLU prints the FAT stamp of its directory entry (_io_mfs_dir_read
// 0xe88e2..0xe8926: month, day, year 1980 + n, hour, minute, seconds x 2 in local time).  Pure logic; any thread
// (localtime_r of the process TZ).

#include <cstdint>

namespace telnetshell
{

// The fields of one FAT stamp as _io_mfs_dir_read prints them.
struct FatStamp
{
  int month = 0;
  int day = 0;
  int year = 1980;
  int hour = 0;
  int minute = 0;
  int second = 0;
};

// FAT stamp of the local time of `mtime` (Unix seconds): seconds rounded down to even (FAT keeps 2-s steps).  0 or a
// time outside the FAT range 1980..2107 (a write before the clock was set) gives the zero stamp 00-00-1980 00:00:00,
// the panel's text for "no date" since 0.1.273.
FatStamp fat_stamp(std::int64_t mtime);

// Three-letter month name of the unix `dir` format (CLU table "months" at 0xe8a94: "Jan" .. "Dec") for `month`
// 1..12; "" for month 0 (the CLU would read the word before its table, Z-186) and any other value.
const char *month_name(int month);

} // namespace telnetshell
