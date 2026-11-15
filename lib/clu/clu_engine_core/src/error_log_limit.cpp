// Per-source log rate limit of Lua runtime errors (see error_log_limit.h, Z-880).

#include "error_log_limit.h"

#include <cstdio>
#include <cstring>

#include "message_fit.h"

namespace grenton::runtime
{
namespace
{

// FNV-1a 32-bit offset basis and prime.
constexpr std::uint32_t kFnvBasis = 2166136261u;
constexpr std::uint32_t kFnvPrime = 16777619u;

// `a + b` saturated at the largest uint32.
std::uint32_t add_sat(std::uint32_t a, std::uint32_t b)
{
  const std::uint32_t sum = a + b;
  return sum < a ? UINT32_MAX : sum;
}

// True when at least `ms` passed from `since` to `now` (wrap-safe).
bool elapsed(std::uint32_t now, std::uint32_t since, std::uint32_t ms)
{
  return now - since >= ms;
}

} // namespace

// FNV-1a over the bytes of `text` up to its NUL.
std::uint32_t error_text_hash(const char *text)
{
  std::uint32_t h = kFnvBasis;
  if (text == nullptr)
  {
    return h;
  }
  for (const char *p = text; *p != '\0'; ++p)
  {
    h ^= static_cast<unsigned char>(*p);
    h *= kFnvPrime;
  }
  return h;
}

// The head "lua error in <name> (<site>[, <n> more not logged]): " (cut by snprintf when even it does not fit),
// then the text fitted into what is left.
std::size_t format_error_line(char *out, std::size_t cap, const char *name, const char *site, std::uint32_t repeats,
                              const char *text)
{
  if (out == nullptr || cap == 0)
  {
    return 0;
  }
  const char *n = name != nullptr ? name : "";
  const char *s = site != nullptr ? site : "";
  const int head = repeats == 0 ? std::snprintf(out, cap, "lua error in %s (%s): ", n, s)
                                : std::snprintf(out, cap, "lua error in %s (%s, %lu more not logged): ", n, s,
                                                static_cast<unsigned long>(repeats));
  const std::size_t used = head < 0 ? 0 : static_cast<std::size_t>(head);
  if (used + 1 >= cap)
  {
    return std::strlen(out);
  }
  return used + fit_message(out + used, cap - used, text != nullptr ? text : "");
}

// snprintf of the count line, length clamped to what was written.
std::size_t format_error_count_line(char *out, std::size_t cap, const char *name, std::uint32_t repeats)
{
  if (out == nullptr || cap == 0)
  {
    return 0;
  }
  std::snprintf(out, cap, "lua error in %s: %lu more not logged", name != nullptr ? name : "",
                static_cast<unsigned long>(repeats));
  return std::strlen(out);
}

// Keeps the caller's table (cleared) and the times.
ErrorLogLimit::ErrorLogLimit(ErrorLogSource *table, std::size_t cap, ErrorLogTiming timing)
    : table_(table), cap_(table != nullptr ? cap : 0), timing_(timing)
{
  reset();
}

// Clears every entry of the table.
void ErrorLogLimit::reset()
{
  for (std::size_t i = 0; i < cap_; ++i)
  {
    table_[i] = ErrorLogSource{};
  }
}

// Linear search: the table holds a handful of sources.
ErrorLogSource *ErrorLogLimit::find(std::int32_t source)
{
  for (std::size_t i = 0; i < cap_; ++i)
  {
    if (table_[i].used && table_[i].source == source)
    {
      return &table_[i];
    }
  }
  return nullptr;
}

// First free entry, else the entry with the oldest last error (age measured from `now_ms`, wrap-safe).
ErrorLogSource *ErrorLogLimit::claim(std::uint32_t now_ms, ErrorLogLine &line)
{
  ErrorLogSource *oldest = nullptr;
  for (std::size_t i = 0; i < cap_; ++i)
  {
    ErrorLogSource &e = table_[i];
    if (!e.used)
    {
      return &e;
    }
    if (oldest == nullptr || now_ms - e.last_ms > now_ms - oldest->last_ms)
    {
      oldest = &e;
    }
  }
  if (oldest != nullptr && oldest->pending != 0)
  {
    line.evicted = true;
    line.evicted_source = oldest->source;
    line.evicted_repeats = oldest->pending;
  }
  return oldest;
}

// New source: logged.  Known source: logged when its text changed and change_gap_ms passed, or the same text after
// repeat_ms; otherwise counted.
ErrorLogLine ErrorLogLimit::on_error(std::int32_t source, std::uint32_t hash, std::uint32_t count,
                                     std::uint32_t now_ms)
{
  const std::uint32_t n = count == 0 ? 1 : count;
  ErrorLogLine line;
  ErrorLogSource *e = find(source);
  if (e == nullptr)
  {
    e = claim(now_ms, line);
    line.log = true;
    line.repeats = n - 1;
    if (e != nullptr)
    {
      *e = ErrorLogSource{};
      e->used = true;
      e->source = source;
      e->hash = hash;
      e->logged_ms = now_ms;
      e->last_ms = now_ms;
    }
    return line;
  }
  const bool changed = hash != e->hash;
  const bool due = changed ? elapsed(now_ms, e->logged_ms, timing_.change_gap_ms)
                           : elapsed(now_ms, e->logged_ms, timing_.repeat_ms);
  e->last_ms = now_ms;
  if (!due)
  {
    e->pending = add_sat(e->pending, n);
    return line;
  }
  line.log = true;
  line.repeats = add_sat(e->pending, n - 1);
  e->pending = 0;
  e->hash = hash;
  e->logged_ms = now_ms;
  return line;
}

// The first entry with an unlogged count whose last line is repeat_ms old.
bool ErrorLogLimit::take_due(std::uint32_t now_ms, std::int32_t &source, std::uint32_t &repeats)
{
  for (std::size_t i = 0; i < cap_; ++i)
  {
    ErrorLogSource &e = table_[i];
    if (e.used && e.pending != 0 && elapsed(now_ms, e.logged_ms, timing_.repeat_ms))
    {
      source = e.source;
      repeats = e.pending;
      e.pending = 0;
      e.logged_ms = now_ms;
      return true;
    }
  }
  return false;
}

} // namespace grenton::runtime
