#pragma once

// Record iterator of the TF-Bus record frame `AA addr F0 dataCount cnt {type byte_nr bit_nr data[byte_nr]}×cnt XOR`
// (docs/tfbus-spec.md §2, TF2 §2.3; DFM also code 0x10).
//
// Bound rule (IO8 `HwObjTable__dispatch` 0x4648): the walk ends after `cnt` records or at the first record whose
// data would run into the XOR byte (record start + 3 + byte_nr > dataCount + 3); records before it are kept.  DFM
// `map_obj_dispatch` 0x2c5a walks `cnt` records with no bound at all (it reads past the frame end into its
// receive buffer); the iterator applies the IO8 bound to both flavors, so a frame whose `cnt` exceeds its records
// gives the same records in both and nothing from outside the frame (deviation I-36, Z-815).
//
// Value class over a caller's frame: the thread that owns the frame.

#include <cstdint>

#include "tfbus_frame.h"

namespace tfbus::link
{

// One record of a record frame; `data` points into the frame.
struct Record
{
  uint8_t type;
  uint8_t byte_nr;
  uint8_t bit_nr;
  const uint8_t *data;
};

// Walks the records of one record frame.
class RecordIterator
{
public:
  // Starts at the first record of `frame` (a complete record frame; it must outlive the iterator).
  explicit RecordIterator(const Frame &frame) noexcept;

  // Fills out with the next record and returns true, or returns false at the end (count reached or bound hit).
  bool next(Record &out) noexcept;

private:
  const Frame &frame_;
  uint8_t left_;  // records still announced by cnt
  uint8_t pos_;   // index of the next record header
  uint8_t end_;   // index of the XOR byte
};

}  // namespace tfbus::link
