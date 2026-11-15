#pragma once

// Telnet log queue of the CLU emulation (port 23): what the CLU sends to a telnet client - user script
// logs (logError/.../print at the user level set by the script), developer entries and CLU lines.
// Facts of the CLU (telnet_log, telnet_log_set_level, dump:355722-356001): queue of kQueueBytes, entries cut to
// kEntryMax with "\n" at index 998, every entry dated "%04d-%02d-%02d %02d:%02d:%02d " when asked (also with the
// clock not set), new entries dropped while at most kOverloadIgnoreMs passed since the last overflow (the
// overflow time starts at 0, so the window is also active right after start), and the telnet logging flag
// (telnsrv dbg_enabled) switched by the level setters and forced on in emergency mode.
// Pure logic with an injected clock; no locking: one owner task (grenton) writes and sends.

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string_view>
#include <cstdarg>

namespace telnetlog
{

constexpr std::size_t kQueueBytes = 10000;
constexpr std::size_t kEntryMax = 1000;
constexpr std::uint32_t kOverloadIgnoreMs = 1000;
constexpr std::uint32_t kSendTimeoutMs = 1500;

constexpr std::int8_t kLevelClu = -1;
constexpr std::int8_t kLevelOff = 0;
constexpr std::int8_t kLevelError = 1;
constexpr std::int8_t kLevelWarning = 2;
constexpr std::int8_t kLevelInfo = 3;
constexpr std::int8_t kLevelDebug = 4;

enum class Type : std::uint8_t
{
  Developer,
  User,
  Clu
};

// Name of a log level as the CLU prints it ("OFF", "ERROR", ...; "?" otherwise).
const char *level_name(std::int8_t level);

// Clock hooks: milliseconds since start (null: no overflow window) and the local time (false when it cannot be
// read; the entry then carries the date of time 0, 1970-01-01 00:00:00; null: entries without a date).
struct Clock
{
  std::uint32_t (*now_ms)() = nullptr;
  bool (*local_time)(std::tm &out) = nullptr;
};

// Byte queue of terminated entries in caller storage; front()/pop() take them in order.
class Queue
{
public:
  Queue() = default;
  Queue(const Queue &) = delete;
  Queue &operator=(const Queue &) = delete;

  // Takes the storage and the clock; the queue holds at most min(bytes, kQueueBytes) (the firmware gives the CLU
  // size); false without storage.
  bool init(char *storage, std::size_t bytes, Clock clock);

  // User level 0..4 (others ignored) and its value.
  void set_user_level(std::int8_t level);
  std::int8_t user_level() const { return user_level_; }

  // Developer level 0..4 (others ignored) and its value (CLU feature 32, TelnetLogLevelDev).
  void set_dev_level(std::int8_t level);
  std::int8_t dev_level() const { return dev_level_; }

  // Telnet logging flag of the CLU (telnsrv dbg_enabled): set by the level setters, forced on in emergency mode.
  bool enabled() const { return logging_; }

  // on: forces telnet logging on (emergency mode, docs/non-free/clu-firmware/code/useful-source.c:16158); off: the flag
  // follows the levels again.
  void force_logging(bool on);

  // Formats and queues an entry when the filters pass; true when queued.
  bool log(Type type, std::int8_t level, bool date, const char *fmt, ...) __attribute__((format(printf, 5, 6)));
  bool vlog(Type type, std::int8_t level, bool date, const char *fmt, va_list ap);

  // Oldest entry (empty when none), removal of it, and removal of all.
  std::string_view front() const;
  void pop();
  void clear();

  // Bytes queued and entries dropped on a full queue since start.
  std::size_t used() const { return head_ - tail_; }
  std::uint32_t dropped() const { return dropped_count_; }

private:
  char *storage_ = nullptr;
  std::size_t storage_bytes_ = 0;
  std::size_t limit_ = 0;
  Clock clock_;
  std::int8_t user_level_ = kLevelOff;
  std::int8_t dev_level_ = kLevelOff;
  std::size_t head_ = 0;
  std::size_t tail_ = 0;
  std::uint32_t dropped_count_ = 0;
  bool logging_ = false;
  std::uint32_t overload_timestamp_ = 0;

  void set_level(Type type, std::int8_t level);
  bool passes(Type type, std::int8_t level) const;
};

} // namespace telnetlog
