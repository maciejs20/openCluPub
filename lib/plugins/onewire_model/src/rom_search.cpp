// 1-Wire ROM search over a TripletBus (Maxim AN187).  See rom_search.h.

#include "rom_search.h"

namespace onewire_model
{

// AN187 table: 0/1 -> 0, 1/0 -> 1, 0/0 -> want, 1/1 -> 1.
bool triplet_direction(bool id_bit, bool cmp_bit, bool want)
{
  if (id_bit != cmp_bit)
  {
    return id_bit;
  }
  return id_bit || want;
}

// No branch taken yet.
void RomSearch::begin()
{
  last_ = Rom{};
  last_discrepancy_ = 0;
  last_device_ = false;
}

// AN187 "Search": in every bit position the direction is the previous code's bit before the last
// discrepancy, 1 at it, 0 after it; a new 0-branch conflict becomes the next discrepancy.
SearchResult RomSearch::next(TripletBus &bus, Rom &rom)
{
  if (last_device_)
  {
    return SearchResult::Done;
  }
  bool presence = false;
  if (!bus.reset(presence))
  {
    return SearchResult::BusError;
  }
  if (!presence)
  {
    begin();
    return SearchResult::NoDevices;
  }
  if (!bus.write_byte(kCmdSearchRom))
  {
    return SearchResult::BusError;
  }
  Rom found{};
  int zero_branch = 0;
  for (int bit = 1; bit <= 64; ++bit)
  {
    const int byte = (bit - 1) / 8;
    const uint8_t mask = static_cast<uint8_t>(1u << ((bit - 1) % 8));
    // Before the last discrepancy: the previous code's bit; at it: 1; after it: 0.
    const bool want = bit < last_discrepancy_ ? (last_.b[byte] & mask) != 0 : bit == last_discrepancy_;
    Triplet t;
    if (!bus.triplet(want, t))
    {
      return SearchResult::BusError;
    }
    // Both 1: no active device has this bit position, so a device left the bus during the pass.
    if (t.id_bit && t.cmp_bit)
    {
      begin();
      return SearchResult::BusError;
    }
    // Both 0: a conflict; the 0 branch is remembered so the next pass takes the 1 branch here.
    if (!t.id_bit && !t.cmp_bit && !t.dir)
    {
      zero_branch = bit;
    }
    if (t.dir)
    {
      found.b[byte] = static_cast<uint8_t>(found.b[byte] | mask);
    }
  }
  if (!rom_valid(found))
  {
    begin();
    return SearchResult::CrcError;
  }
  last_ = found;
  last_discrepancy_ = zero_branch;
  last_device_ = zero_branch == 0;
  rom = found;
  return SearchResult::Found;
}

// Names of docs/api.md.
const char *search_result_name(SearchResult r)
{
  switch (r)
  {
  case SearchResult::Found: return "found";
  case SearchResult::Done: return "done";
  case SearchResult::NoDevices: return "no_devices";
  case SearchResult::BusError: return "bus_error";
  case SearchResult::CrcError: return "crc_error";
  }
  return "bus_error";
}

namespace
{
// True when pass `p` is a problem pass (not Done, or the table full).
bool scan_problem(const ScanPass &p)
{
  return p.result != SearchResult::Done || p.full;
}
} // namespace

// Log decision of a finished pass (contract in rom_search.h).
ScanLog scan_log(bool first, const ScanPass &prev, const ScanPass &now)
{
  if (scan_problem(now))
  {
    const bool same = !first && scan_problem(prev) && prev.result == now.result && prev.full == now.full;
    return same ? ScanLog::None : ScanLog::Warn;
  }
  if (first || prev.found == now.found)
  {
    return ScanLog::None;
  }
  return ScanLog::Info;
}

} // namespace onewire_model
