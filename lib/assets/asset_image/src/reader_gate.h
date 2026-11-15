#pragma once

// Gate between the readers of the mapped assets partition and the one writer that rewrites it (POST
// /api/ota/assets, Z-188).  A reader enters before it may touch the mapped data and leaves afterwards; enter() tells
// whether the gate is open.  Every reader is counted, admitted or not, because a refused reader may still run code
// that reads data handed out earlier (the OLED render reads the hi-res font pointers): the writer closes the gate,
// waits until no reader at all is inside, and only then unmaps and erases the partition; after the written image is
// checked it opens the gate again.
//
// Pure logic with std::atomic (sequentially consistent): any task.  Invariant: once closed() and idle() hold, every
// reader that enters later sees the gate closed.  The object must live in internal RAM (read-modify-write atomics do
// not work on PSRAM, CLAUDE.md §2).

#include <atomic>
#include <cstdint>

namespace asset_image
{

class ReaderGate
{
public:
  // Counts a reader (it must call leave() in every case) and returns true when the gate is open: only then may the
  // reader use the mapped data.
  bool enter();
  // Ends a reader counted by enter().
  void leave();
  // Writer: no new reader is admitted from now on (readers inside stay until they leave).
  void close();
  // Writer: readers are admitted again.
  void open();
  // True while the gate is closed.
  bool closed() const;
  // True when no reader is inside.
  bool idle() const;

private:
  std::atomic<std::uint16_t> readers_{0};
  std::atomic<bool> closed_{true}; // closed until the first check accepted an image
};

} // namespace asset_image
