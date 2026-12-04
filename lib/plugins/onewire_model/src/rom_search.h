#pragma once

// 1-Wire ROM search (Maxim application note 187): finds the ROM codes of all devices on the bus, one per
// call of next(), resolving the branch conflicts where two devices differ in a bit.  The bus is reached
// through the TripletBus interface, so the same code runs on the RMT driver (src/bsp/onewire) and on the
// simulated buses of the native tests.
//
// Not thread-safe: one RomSearch belongs to the task that drives the bus (cluio).

#include <cstdint>

#include "onewire_proto.h"

namespace onewire_model
{

// Result of one search triplet: the bit read, its complement read, and the direction written.
struct Triplet
{
  bool id_bit = false;   // first read slot: wired AND of the bit of every active device
  bool cmp_bit = false;  // second read slot: wired AND of the complement
  bool dir = false;      // direction written (and taken by the devices that stay active)
};

// Direction a triplet writes after its two read slots: the bit read when the slots differ (every active
// device has that bit), `want` on a conflict (both 0).  Both 1 (no device) writes 1, which no device
// follows.  The driver calls it between the read slots and the write slot.
bool triplet_direction(bool id_bit, bool cmp_bit, bool want);

// Bus operations the search needs.  Every call is bounded in time by the implementation; false = the
// bus did not answer (driver timeout or error), which ends the search.
class TripletBus
{
public:
  virtual ~TripletBus() = default;
  // Reset pulse; `presence` true when a device answered.
  virtual bool reset(bool &presence) = 0;
  // Writes one byte, least significant bit first.
  virtual bool write_byte(uint8_t value) = 0;
  // Reads two slots and writes one bit: `dir` when both reads are 0 (a conflict), else the bit read.
  virtual bool triplet(bool dir, Triplet &out) = 0;
};

// Result of next().
enum class SearchResult : uint8_t
{
  Found = 0,   // `rom` holds the next device (CRC checked)
  Done,        // the previous call found the last device; nothing more
  NoDevices,   // no presence pulse: the bus is empty or not pulled up
  BusError,    // both read slots 1 while devices were active (a device left, noise), or the bus timed out
  CrcError,    // the code read has a wrong CRC (noise); the search restarts on the next call
};

// State of one search pass over the bus.
class RomSearch
{
public:
  // Starts a new pass (the next call of next() returns the device with the lowest ROM first).
  void begin();
  // Finds the next device.  After Done, NoDevices, BusError or CrcError the pass is over; begin() starts
  // a new one.
  SearchResult next(TripletBus &bus, Rom &rom);

private:
  Rom last_{};
  int last_discrepancy_ = 0;  // 1-based bit position of the last branch taken as 0; 0 = none
  bool last_device_ = false;
};

// API text of a result ("found", "done", "no_devices", "bus_error", "crc_error"; docs/api.md).
const char *search_result_name(SearchResult r);

// Log line for a finished scan pass (Z-1006, op. 2026-12-02: a normal pass logs nothing).
enum class ScanLog : uint8_t
{
  None = 0, // nothing to log: a clean pass, or the same problem as the previous pass (already reported)
  Warn,     // a problem pass (not Done, or the table full) whose result differs from the previous pass
  Info,     // a clean pass that found a different number of devices than the previous pass
};

// One finished pass: its result, whether the table was full, the devices found.
struct ScanPass
{
  SearchResult result;
  bool full;
  uint8_t found;
};

// Log decision for pass `now`; `prev` is the previous pass of the bus, `first` true when there was none.  A first
// clean pass logs nothing; a problem repeated in every pass is logged once, again only after a change.
ScanLog scan_log(bool first, const ScanPass &prev, const ScanPass &now);

} // namespace onewire_model
