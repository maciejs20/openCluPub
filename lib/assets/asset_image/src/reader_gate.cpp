// Reader gate of the mapped assets partition (reader_gate.h): a reader counter and a closed flag, both sequentially
// consistent, so a reader that counted itself after the writer saw the counter at zero also sees the gate closed.

#include "reader_gate.h"

namespace asset_image
{

// Count first, then look at the flag: a writer that closed the gate and then saw zero readers cannot miss a reader
// that is past this check.
bool ReaderGate::enter()
{
  readers_.fetch_add(1);
  return !closed_.load();
}

// Uncounts a reader.
void ReaderGate::leave()
{
  readers_.fetch_sub(1);
}

// Refuses new readers.
void ReaderGate::close()
{
  closed_.store(true);
}

// Admits readers again.
void ReaderGate::open()
{
  closed_.store(false);
}

// Flag read.
bool ReaderGate::closed() const
{
  return closed_.load();
}

// Counter read: admitted and refused readers alike.
bool ReaderGate::idle() const
{
  return readers_.load() == 0;
}

} // namespace asset_image
