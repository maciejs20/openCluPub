// Telnet log queue of the CLU emulation (see telnet_log.h): level filter, overload pause, entry format and the byte
// queue the telnet server sends from. Pure logic, tested natively.

#include "telnet_log.h"
#include <cstdio>
#include <cstring>

namespace telnetlog
{
namespace
{

// Writes the entry date "%04d-%02d-%02d %02d:%02d:%02d " (LOG_TIME_FMT, ?_6 at 0x357cc) of `clock` to `out`;
// a clock that cannot be read gives the date of time 0, and a clock without a local time hook gives no date.
// Returns the characters written.
std::size_t format_date(const Clock &clock, char *out, std::size_t cap)
{
  if (clock.local_time == nullptr)
  {
    return 0;
  }
  std::tm tm_info{};
  tm_info.tm_year = 70;
  tm_info.tm_mday = 1;
  std::tm read{};
  if (clock.local_time(read))
  {
    tm_info = read;
  }
  const int n = std::snprintf(out, cap, "%04d-%02d-%02d %02d:%02d:%02d ", tm_info.tm_year + 1900,
                              tm_info.tm_mon + 1, tm_info.tm_mday, tm_info.tm_hour, tm_info.tm_min, tm_info.tm_sec);
  return n > 0 ? static_cast<std::size_t>(n) : 0;
}

} // namespace

// Name of a log level ("OFF", "ERROR", ...) as the CLU prints it; "?" for an unknown value.
const char *level_name(std::int8_t level)
{
  switch (level)
  {
    case kLevelOff: return "OFF";
    case kLevelError: return "ERROR";
    case kLevelWarning: return "WARNING";
    case kLevelInfo: return "INFO";
    case kLevelDebug: return "DEBUG";
    default: return "UNKNOWN";
  }
}

// Takes `storage` of `bytes` and the clock; the queue limit is `bytes`, at most the CLU's kQueueBytes.  Empties the
// queue, sets both levels OFF, telnet logging off and the overflow time to 0 (CLU start state).  false without storage.
bool Queue::init(char *storage, std::size_t bytes, Clock clock)
{
  if (storage == nullptr || bytes == 0)
  {
    return false;
  }
  storage_ = storage;
  storage_bytes_ = bytes;
  limit_ = bytes < kQueueBytes ? bytes : kQueueBytes;
  clock_ = clock;
  user_level_ = kLevelOff;
  dev_level_ = kLevelOff;
  head_ = 0;
  tail_ = 0;
  dropped_count_ = 0;
  logging_ = false;
  overload_timestamp_ = 0;
  if (storage_)
  {
    std::memset(storage_, 0, storage_bytes_);
  }
  return true;
}

// Sets the user log level (0..4); other values are ignored like the Lua setter of the CLU does.
void Queue::set_user_level(std::int8_t level)
{
  set_level(Type::User, level);
}

// Sets the developer log level (0..4, lLocalCluClass_TelnetLogLevelDev dump:273895); other values are ignored.
void Queue::set_dev_level(std::int8_t level)
{
  set_level(Type::Developer, level);
}

// telnet_log_set_level (dump:355884): a changed level queues the CLU line "<Developer|User> logging level changed
// to: <name>"; then, also for an unchanged level, telnet logging goes off when both levels are OFF and on when
// either is above OFF (this also ends the logging forced by emergency mode when both are OFF).
void Queue::set_level(Type type, std::int8_t level)
{
  if (level < kLevelOff || level > kLevelDebug)
  {
    return;
  }
  std::int8_t &current = type == Type::Developer ? dev_level_ : user_level_;
  if (level != current)
  {
    current = level;
    const char *who = type == Type::Developer ? "Developer" : "User";
    log(Type::Clu, kLevelClu, true, "[CLU] %s logging level changed to: %s\n", who, level_name(level));
  }
  logging_ = user_level_ != kLevelOff || dev_level_ != kLevelOff;
}

// Emergency mode of the CLU sets telnet logging on at start (telnsrv_set_dbg_enabled(TRUE),
// docs/non-free/clu-firmware/code/useful-source.c:16158); `on` false (emergency mode left by a script reload of the
// panel)
// makes the flag follow the levels again.
void Queue::force_logging(bool on)
{
  logging_ = on || user_level_ != kLevelOff || dev_level_ != kLevelOff;
}

// printf-style front end of vlog().
bool Queue::log(Type type, std::int8_t level, bool date, const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  bool res = vlog(type, level, date, fmt, ap);
  va_end(ap);
  return res;
}

// Level filters of telnet_log (dump:355722): with telnet logging off only CLU entries pass; then a developer entry
// needs level <= developer level, a user entry level <= user level, and level -1 (CLU) always passes.
bool Queue::passes(Type type, std::int8_t level) const
{
  if (!logging_ && type != Type::Clu)
  {
    return false;
  }
  if (type == Type::Developer && level <= dev_level_)
  {
    return true;
  }
  if (type == Type::User && level <= user_level_)
  {
    return true;
  }
  return level == kLevelClu;
}

// Formats one entry and queues it when the filters pass (passes()), and more than kOverloadIgnoreMs passed since
// the last overflow (tickstamp_is_timeout: elapsed > 1000; the overflow time starts at 0, so entries in the first
// 1000 ms after start are dropped too; without a clock this check is skipped).  With `date` the entry starts with
// the local time in the CLU format, also when the clock is not set (no date without a local time hook).  Entries
// are cut to kEntryMax like the CLU; a full queue counts a drop and restarts the window.  Returns true when queued.
bool Queue::vlog(Type type, std::int8_t level, bool date, const char *fmt, va_list ap)
{
  if (!storage_ || !passes(type, level))
  {
    return false;
  }

  const std::uint32_t now = clock_.now_ms ? clock_.now_ms() : 0;
  if (clock_.now_ms != nullptr && now - overload_timestamp_ <= kOverloadIgnoreMs)
  {
    return false;
  }

  char entry_buf[kEntryMax + 24];
  const std::size_t date_len = date ? format_date(clock_, entry_buf, sizeof(entry_buf)) : 0;

  // The message fills the rest of the kEntryMax bytes (vsnprintf with LOGGING_DATA_MAX_SIZE_FOR_SINGLE_LOG -
  // log_len at 0xbb646).
  const std::size_t room = date_len < kEntryMax ? kEntryMax - date_len : 1;
  if (std::vsnprintf(entry_buf + date_len, room, fmt, ap) < 0)
  {
    return false;
  }

  std::size_t new_entry_size = std::strlen(entry_buf) + 1;
  // An entry of exactly kEntryMax bytes with its zero gets '\n' at index 998 (0xbb666).
  if (new_entry_size >= kEntryMax)
  {
    new_entry_size = kEntryMax;
    entry_buf[kEntryMax - 2] = '\n';
    entry_buf[kEntryMax - 1] = '\0';
  }

  // The queue limit is the CLU size (kQueueBytes) or a smaller storage given by the caller: an entry that does not fit
  // is dropped like on a full CLU queue, also one longer than a smaller queue.
  if (used() + new_entry_size > limit_)
  {
    dropped_count_++;
    overload_timestamp_ = now;
    return false;
  }

  // Fits in the limit but not after the head: move the queued bytes to the start of the storage.
  if (head_ + new_entry_size > storage_bytes_)
  {
    if (tail_ > 0)
    {
      std::memmove(storage_, storage_ + tail_, head_ - tail_);
      head_ -= tail_;
      tail_ = 0;
    }
  }

  std::memcpy(storage_ + head_, entry_buf, new_entry_size);
  head_ += new_entry_size;
  return true;
}

// Oldest queued entry (empty view when the queue is empty).
std::string_view Queue::front() const
{
  if (tail_ == head_)
  {
    return std::string_view{};
  }
  return std::string_view(storage_ + tail_, std::strlen(storage_ + tail_));
}

// Removes the oldest entry; rewinds both ends when the queue becomes empty.
void Queue::pop()
{
  if (tail_ == head_)
  {
    return;
  }
  std::size_t len = std::strlen(storage_ + tail_);
  tail_ += len + 1;
  if (tail_ == head_)
  {
    tail_ = 0;
    head_ = 0;
  }
}

// Empties the queue (_delete_all_logs, dump:355572); the overflow time stays as in the CLU.
void Queue::clear()
{
  head_ = 0;
  tail_ = 0;
}

} // namespace telnetlog
