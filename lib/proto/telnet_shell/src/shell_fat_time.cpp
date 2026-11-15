// FAT stamp and month names of the port 24 `dir` lines (see shell_fat_time.h).  Pure logic, tested natively
// (test_telnet_shell_cmds).

#include "shell_fat_time.h"

#include <ctime>

namespace telnetshell
{

// Local time of `mtime` in FAT fields; the zero stamp for 0 and outside 1980..2107.
FatStamp fat_stamp(std::int64_t mtime)
{
  FatStamp out;
  if (mtime <= 0)
  {
    return out;
  }
  const std::time_t t = static_cast<std::time_t>(mtime);
  std::tm tm{};
  if (localtime_r(&t, &tm) == nullptr)
  {
    return out;
  }
  const int year = tm.tm_year + 1900;
  // FAT stores the year as 1980 + 7 bits.
  if (year < 1980 || year > 2107)
  {
    return out;
  }
  out.month = tm.tm_mon + 1;
  out.day = tm.tm_mday;
  out.year = year;
  out.hour = tm.tm_hour;
  out.minute = tm.tm_min;
  out.second = tm.tm_sec / 2 * 2;
  return out;
}

// Month names of the CLU table (0x38b50..0x38b7c).
const char *month_name(int month)
{
  static constexpr const char *kMonths[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                              "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  return month >= 1 && month <= 12 ? kMonths[month - 1] : "";
}

} // namespace telnetshell
