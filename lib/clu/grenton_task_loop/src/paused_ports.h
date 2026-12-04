#pragma once

// Port inputs during the CLU emulation pause of the full hardware test (Z-1016): while paused the grenton task
// drains the port-input and port-value queues every pass and keeps only the latest value per port, so no edge is
// replayed.  At the resume each port whose latest value differs from the value Lua last saw is delivered once, as a
// value change.  The table also tracks what Lua saw in normal running (note_seen).  Pure state, no logging; one
// owner task (grenton).  Value needs operator==.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace grenton::task_loop
{

// Whether a refused post to a port queue counts toward the overflow fault: never while the pause is active (the
// grenton task then drains the queues itself and keeps the latest value per port).
bool counts_port_overflow(bool pause_active);

// Latest value per port while paused, and the value Lua last saw per port (see the file comment).
template <typename Value> class PausedPorts
{
public:
  // `capacity`: the most ports tracked; a new port beyond it is refused by note_seen()/record().
  explicit PausedPorts(std::size_t capacity) : capacity_(capacity)
  {
  }

  // Records that Lua got `value` on port `key` in normal running.  False when the table is full (not tracked).
  bool note_seen(std::uint64_t key, const Value &value)
  {
    Entry *e = find_or_add(key);
    if (e == nullptr)
    {
      return false;
    }
    e->seen = value;
    e->has_seen = true;
    return true;
  }

  // While paused: keeps `value` as the latest of port `key` (older values of that port are dropped).  False when
  // the table is full and the port is new.
  bool record(std::uint64_t key, const Value &value)
  {
    Entry *e = find_or_add(key);
    if (e == nullptr)
    {
      return false;
    }
    e->latest = value;
    e->pending = true;
    return true;
  }

  // At the resume: calls deliver(key, value) once for every port recorded during the pause whose latest value
  // differs from the one Lua last saw (or that Lua never saw), records it as seen and clears every pending mark.
  // A second call delivers nothing until record() runs again.  Returns the number of ports delivered.
  template <typename Deliver> std::size_t release(Deliver &&deliver)
  {
    std::size_t delivered = 0;
    for (Entry &e : entries_)
    {
      if (!e.pending)
      {
        continue;
      }
      e.pending = false;
      if (e.has_seen && e.seen == e.latest)
      {
        continue;
      }
      deliver(e.key, e.latest);
      e.seen = e.latest;
      e.has_seen = true;
      ++delivered;
    }
    return delivered;
  }

  // At the resume when Lua cannot take the values (no open Vm): clears every pending mark, delivers nothing.
  void discard()
  {
    for (Entry &e : entries_)
    {
      e.pending = false;
    }
  }

  // Number of ports pending delivery.
  std::size_t pending() const
  {
    std::size_t n = 0;
    for (const Entry &e : entries_)
    {
      n += e.pending ? 1U : 0U;
    }
    return n;
  }

private:
  struct Entry
  {
    std::uint64_t key = 0;
    Value seen{};
    Value latest{};
    bool has_seen = false;
    bool pending = false;
  };

  // The entry of `key`, added when missing; nullptr when the table is full.
  Entry *find_or_add(std::uint64_t key)
  {
    for (Entry &e : entries_)
    {
      if (e.key == key)
      {
        return &e;
      }
    }
    if (entries_.size() >= capacity_)
    {
      return nullptr;
    }
    entries_.push_back(Entry{});
    entries_.back().key = key;
    return &entries_.back();
  }

  std::vector<Entry> entries_;
  std::size_t capacity_;
};

} // namespace grenton::task_loop
