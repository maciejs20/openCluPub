// Record iterator of the TF-Bus record frame (tfbus_records.h), with the bound of IO8 `HwObjTable__dispatch` 0x4648.
#include "tfbus_records.h"

namespace tfbus::link
{

namespace
{

// Index of cnt and of the first record in a record frame.
constexpr uint8_t kCountIndex = 4;
constexpr uint8_t kFirstRecord = 5;
// Bytes of a record header: type, byte_nr, bit_nr.
constexpr uint8_t kRecordHeader = 3;

}  // namespace

// The XOR byte is dataCount + 3 (frame length dataCount + 4); a shorter frame ends the walk at its own XOR.
RecordIterator::RecordIterator(const Frame &frame) noexcept
    : frame_(frame), left_(0), pos_(kFirstRecord), end_(0)
{
  if (frame.len <= kFirstRecord)
  {
    return;
  }
  const unsigned by_count = frame.bytes[3] + 3U;
  const unsigned by_len = frame.len - 1U;
  end_ = static_cast<uint8_t>(by_count < by_len ? by_count : by_len);
  left_ = frame.bytes[kCountIndex];
}

// Next record while cnt lasts and the record ends before the XOR byte.
bool RecordIterator::next(Record &out) noexcept
{
  if (left_ == 0 || pos_ >= end_)
  {
    return false;
  }
  const uint8_t byte_nr = frame_.bytes[pos_ + 1];
  if (pos_ + kRecordHeader + byte_nr > end_)
  {
    left_ = 0;
    return false;
  }
  out.type = frame_.bytes[pos_];
  out.byte_nr = byte_nr;
  out.bit_nr = frame_.bytes[pos_ + 2];
  out.data = frame_.bytes.data() + pos_ + kRecordHeader;
  pos_ = static_cast<uint8_t>(pos_ + kRecordHeader + byte_nr);
  --left_;
  return true;
}

}  // namespace tfbus::link
