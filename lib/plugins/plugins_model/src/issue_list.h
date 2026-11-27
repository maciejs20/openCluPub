#pragma once

// Bounded list of binding issues shared by the plugins (mqtt, modbus, onewire, esp32, pcf857x): keeps the first N
// entries and counts every one added, the count saturating at 255.  Pure value type, no state outside the object;
// each object is used by one task at a time (its owner), a published copy under the owner's view lock.

#include <cstddef>
#include <cstdint>

namespace plugins
{

// T = the issue record (the plugins use BindingIssueView), N = entries kept.
template <typename T, std::size_t N>
class IssueList
{
public:
  static_assert(N > 0 && N <= UINT8_MAX, "the kept count must fit the uint8_t count");

  // Records one issue: stored when fewer than N are kept, counted always (saturating at 255).
  void add(const T &issue)
  {
    if (count_ < N)
    {
      items_[count_] = issue;
    }
    if (count_ < UINT8_MAX)
    {
      ++count_;
    }
  }

  // Number of issues added since the last clear(), saturated at 255.
  uint8_t count() const
  {
    return count_;
  }

  // Number of issues stored: min(count(), N).
  uint8_t kept() const
  {
    return count_ < N ? count_ : static_cast<uint8_t>(N);
  }

  // Stored issue `i` (caller checks i < kept()).
  const T &at(std::size_t i) const
  {
    return items_[i];
  }

  // Forgets every issue (the stored records stay until overwritten; kept() is 0).
  void clear()
  {
    count_ = 0;
  }

private:
  T items_[N] = {};
  uint8_t count_ = 0;
};

} // namespace plugins
