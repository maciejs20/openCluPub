// Tracker of the active fault instances (fault_tracker.h). Pure: the owner task only.

#include "fault_tracker.h"

#include <cstdio>
#include <cstring>

namespace faults
{

// See fault_tracker.h. A table above 255 entries is used up to 255 (counts are uint8_t).
Tracker::Tracker(std::span<Entry> table, uint8_t per_code)
    : table_(table.first(table.size() < 255 ? table.size() : 255)), per_code_(per_code)
{
}

// See fault_tracker.h.
void Tracker::begin(uint32_t now_ms)
{
  now_ms_ = now_ms;
  for (uint8_t i = 0; i < count_; ++i)
  {
    table_[i].seen = false;
  }
  rest_.fill(0);
}

// See fault_tracker.h.
void Tracker::add(uint8_t code, const char *source)
{
  if (code >= kFullCount)
  {
    return;
  }
  const char *src = source != nullptr ? source : "";
  const uint8_t i = find(code, src);
  if (i < count_)
  {
    table_[i].seen = true;
    return;
  }
  if (count_ >= table_.size() || count_of(code) >= per_code_)
  {
    if (rest_[code] < UINT16_MAX)
    {
      ++rest_[code];
    }
    return;
  }
  insert(code, src);
}

// See fault_tracker.h.
void Tracker::more(uint8_t code, uint16_t n)
{
  if (code >= kFullCount)
  {
    return;
  }
  const uint32_t sum = static_cast<uint32_t>(rest_[code]) + n;
  rest_[code] = static_cast<uint16_t>(sum < UINT16_MAX ? sum : UINT16_MAX);
}

// See fault_tracker.h.
void Tracker::end()
{
  uint8_t kept = 0;
  for (uint8_t i = 0; i < count_; ++i)
  {
    if (table_[i].seen)
    {
      table_[kept++] = table_[i];
    }
  }
  count_ = kept;
}

// See fault_tracker.h.
std::span<const Entry> Tracker::entries() const
{
  return { table_.data(), count_ };
}

// See fault_tracker.h.
uint16_t Tracker::rest(uint8_t code) const
{
  return code < kFullCount ? rest_[code] : 0;
}

// See fault_tracker.h.
uint8_t Tracker::find(uint8_t code, const char *source) const
{
  for (uint8_t i = 0; i < count_; ++i)
  {
    if (table_[i].code == code && std::strncmp(table_[i].source, source, kSourceBytes - 1) == 0)
    {
      return i;
    }
  }
  return count_;
}

// See fault_tracker.h.
uint8_t Tracker::count_of(uint8_t code) const
{
  uint8_t n = 0;
  for (uint8_t i = 0; i < count_; ++i)
  {
    n = static_cast<uint8_t>(n + (table_[i].code == code ? 1 : 0));
  }
  return n;
}

// See fault_tracker.h.
void Tracker::insert(uint8_t code, const char *source)
{
  uint8_t at = count_;
  while (at > 0 && table_[at - 1].code > code)
  {
    table_[at] = table_[at - 1];
    --at;
  }
  Entry &e = table_[at];
  e.code = code;
  std::snprintf(e.source, sizeof e.source, "%s", source);
  e.first_seen_ms = now_ms_;
  e.seen = true;
  ++count_;
}

namespace
{

// True when the code at full-catalogue index `code` belongs to one of `areas`.
bool in_areas(uint8_t code, std::span<const std::string_view> areas)
{
  if (code >= kFullCount)
  {
    return false;
  }
  const std::string_view c = kFull[code].code;
  const std::string_view area = c.substr(0, c.find('.'));
  for (const std::string_view a : areas)
  {
    if (a == area)
    {
      return true;
    }
  }
  return false;
}

} // namespace

// See fault_tracker.h.
uint16_t count_areas(std::span<const Entry> entries, std::span<const uint16_t> rest,
                     std::span<const std::string_view> areas)
{
  uint32_t n = 0;
  for (const Entry &e : entries)
  {
    n += in_areas(e.code, areas) ? 1u : 0u;
  }
  for (std::size_t c = 0; c < rest.size() && c < kFullCount; ++c)
  {
    n += in_areas(static_cast<uint8_t>(c), areas) ? rest[c] : 0u;
  }
  return static_cast<uint16_t>(n < UINT16_MAX ? n : UINT16_MAX);
}

} // namespace faults
