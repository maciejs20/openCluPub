// Reply and broadcast builders of the TF-Bus link (tfbus_reply.h).
#include "tfbus_reply.h"

#include "tfbus_xor.h"

namespace tfbus::link
{

namespace
{

// Bytes of the SEEK reply data: SN (4) + hwType, fwType, fwApiVer.
constexpr uint8_t kSeekDataLen = 7;
// Bytes of the serial number on the bus.
constexpr uint8_t kSerialLen = 4;
// DFM hub record (DFM `proto_h_setlocaddr` 0x455c): type 0x0C, 5 data bytes (SN + 1), bit_nr 0, last byte 1.
constexpr uint8_t kHubRecordType = 0x0C;
constexpr uint8_t kHubRecordFlag = 0x01;
// Header bytes of a slave reply before its data: AA, 00, L.
constexpr uint8_t kReplyHeader = 3;
// Bytes of a record header: type, byte_nr, bit_nr.
constexpr uint8_t kRecordHeader = 3;
// CLU record rules (docs/tfbus-spec.md §3.4, Z-840).  0x0B 1-Wire value: byte_nr 3, any other value is an ASSERT
// that halts the CLU (dump 378700-378712).  0x0D 1-Wire state: byte_nr 2, else the same ASSERT (dump 378794-378806).
// 0x01 outputs: byte_nr above 1 is ignored by the CLU (dump 378266-378330).  0x02 analog value: bit_nr below 8 is
// ignored (TFBus_2_0_ActionAin asm 0xc4d4e-0xc4d5c, dump 378474-378480); a bit_nr that is not a multiple of 8 (and
// more than 8 channels) only prints a debug line and the record is used (asm 0xc4d2a-0xc4d4a, dump 378455-378473;
// 5.15.24 ann:166868-166904; Z-850).
constexpr uint8_t kRecordOutputs = 0x01;
constexpr uint8_t kRecordAnalog = 0x02;
constexpr uint8_t kRecordOneWireValue = 0x0B;
constexpr uint8_t kRecordOneWireState = 0x0D;
constexpr uint8_t kOneWireValueBytes = 3;
constexpr uint8_t kOneWireStateBytes = 2;
constexpr uint8_t kOutputsMaxBytes = 1;
constexpr uint8_t kAnalogBitStep = 8;

// True when the CLU accepts a record of `type` with `byte_nr` and `bit_nr` (rules above); other types are free.
bool record_allowed(uint8_t type, uint8_t byte_nr, uint8_t bit_nr) noexcept
{
  switch (type)
  {
  case kRecordOneWireValue:
    return byte_nr == kOneWireValueBytes;
  case kRecordOneWireState:
    return byte_nr == kOneWireStateBytes;
  case kRecordOutputs:
    return byte_nr <= kOutputsMaxBytes;
  case kRecordAnalog:
    return bit_nr >= kAnalogBitStep;
  default:
    return true;
  }
}

// Writes the serial number little endian at dst; any thread.
void put_serial(uint32_t serial, uint8_t *dst) noexcept
{
  for (uint8_t i = 0; i < kSerialLen; ++i)
  {
    dst[i] = static_cast<uint8_t>(serial >> (8U * i));
  }
}

// Writes the reply header with length byte L, the XOR after `data_len` data bytes and the frame length.
void close_reply(uint8_t len_byte, uint8_t data_len, Frame &out) noexcept
{
  out.bytes[0] = kSync;
  out.bytes[1] = kReplyAddress;
  out.bytes[2] = len_byte;
  const uint8_t end = static_cast<uint8_t>(kReplyHeader + data_len);
  out.bytes[end] = xor_of(out.bytes.data(), end);
  out.len = static_cast<uint8_t>(end + 1);
}

}  // namespace

// ACK; any thread.
void build_ack(Frame &out) noexcept
{
  out = Frame{};
  close_reply(kLenAck, 0, out);
}

// NACK; any thread.
void build_nack(Frame &out) noexcept
{
  out = Frame{};
  close_reply(kLenNack, 0, out);
}

// Data reply with the 31-B limit of `txbuf_add_raw`; any thread.
bool build_data(const uint8_t *data, uint8_t n, Frame &out) noexcept
{
  out = Frame{};
  if (kReplyHeader + n + 1 >= kReplyLimit)
  {
    return false;
  }
  for (uint8_t i = 0; i < n; ++i)
  {
    out.bytes[kReplyHeader + i] = data[i];
  }
  close_reply(static_cast<uint8_t>(n + 1), n, out);
  return true;
}

// SEEK reply; any thread.
void build_seek_reply(uint32_t serial, const Identity &id, Frame &out) noexcept
{
  uint8_t data[kSeekDataLen];
  put_serial(serial, data);
  data[4] = id.hw_type;
  data[5] = id.fw_type;
  data[6] = id.fw_api_ver;
  build_data(data, kSeekDataLen, out);
}

// Serial reply; any thread.
void build_serial(uint32_t serial, Frame &out) noexcept
{
  uint8_t data[kSerialLen];
  put_serial(serial, data);
  build_data(data, kSerialLen, out);
}

// GET_VER reply; any thread.
void build_version(const Identity &id, Frame &out) noexcept
{
  const uint8_t data[4] = {id.ver[0], id.ver[1], id.ver[2], id.hw_ver};
  build_data(data, id.has_hw_ver ? 4 : 3, out);
}

// DFM hub record; any thread.
void build_hub_record(uint32_t serial, Frame &out) noexcept
{
  uint8_t data[kSerialLen + 1];
  put_serial(serial, data);
  data[kSerialLen] = kHubRecordFlag;
  RecordReply reply;
  reply.add(kHubRecordType, sizeof(data), 0, data);
  out = reply.finish();
}

// DL broadcast; any thread.
void build_dl_broadcast(uint16_t group, uint8_t event, Frame &out) noexcept
{
  out = Frame{};
  out.bytes[0] = kSync;
  out.bytes[1] = kBroadcast;
  out.bytes[2] = kCodeDlEvent;
  out.bytes[3] = static_cast<uint8_t>(group & 0xFFU);
  out.bytes[4] = static_cast<uint8_t>(group >> 8U);
  out.bytes[5] = event;
  out.bytes[6] = xor_of(out.bytes.data(), 6);
  out.len = 7;
}

// Empty record reply: the count byte follows the header.
RecordReply::RecordReply() noexcept : end_(kReplyHeader + 1)
{
  frame_.bytes[3] = 0;
}

// Appends a record the CLU accepts (record_allowed, Z-840) while the frame (with its XOR) stays below 31 B
// (`txbuf_add_record` 0x4370); any thread.
bool RecordReply::add(uint8_t type, uint8_t byte_nr, uint8_t bit_nr, const uint8_t *data) noexcept
{
  if (!record_allowed(type, byte_nr, bit_nr))
  {
    return false;
  }
  const unsigned new_total = end_ + 1U + kRecordHeader + byte_nr;
  if (new_total >= kReplyLimit)
  {
    return false;
  }
  frame_.bytes[end_] = type;
  frame_.bytes[end_ + 1] = byte_nr;
  frame_.bytes[end_ + 2] = bit_nr;
  for (uint8_t i = 0; i < byte_nr; ++i)
  {
    frame_.bytes[end_ + kRecordHeader + i] = data[i];
  }
  end_ = static_cast<uint8_t>(end_ + kRecordHeader + byte_nr);
  frame_.bytes[3] = static_cast<uint8_t>(frame_.bytes[3] + 1);
  return true;
}

// Finishes the frame: L = data bytes + 1, XOR after the last record; any thread.
const Frame &RecordReply::finish() noexcept
{
  const uint8_t data_len = static_cast<uint8_t>(end_ - kReplyHeader);
  frame_.bytes[end_] = 0;
  close_reply(static_cast<uint8_t>(data_len + 1), data_len, frame_);
  return frame_;
}

}  // namespace tfbus::link
