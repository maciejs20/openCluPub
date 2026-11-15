// Slave side of Modbus RTU (see modbus_slave.h): register map, request serve, write queue and frame receiver.

#include "modbus_slave.h"

namespace modbus_rtu
{
namespace
{

// Smallest frame: unit, function, CRC.
constexpr std::size_t kMinFrame = 4;
// Bytes of a fixed request (unit, function, address, quantity or value, CRC).
constexpr std::size_t kFixedRequest = 8;
// Header of a multiple write before its data (unit, function, address, quantity, byte count).
constexpr std::size_t kMultiHeader = 7;
// FC 5 values of the specification.
constexpr uint16_t kCoilOn = 0xFF00;
constexpr uint16_t kCoilOff = 0x0000;
// Exception codes the slave answers with.
constexpr uint8_t kExFunction = 1;
constexpr uint8_t kExAddress = 2;
constexpr uint8_t kExValue = 3;
// Bit 7 of the function byte marks an exception response.
constexpr uint8_t kExceptionFlag = 0x80;

// Big-endian 16-bit value at `p`.
uint16_t be16(const uint8_t *p)
{
  return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

// Appends the CRC of the first `n` bytes of `out`; returns the frame length.
std::size_t with_crc(uint8_t *out, std::size_t n)
{
  const uint16_t c = crc16(out, n);
  out[n] = static_cast<uint8_t>(c & 0xFF);
  out[n + 1] = static_cast<uint8_t>(c >> 8);
  return n + 2;
}

// Register table of a function code (FC 1/5/15 coils, 2 discrete inputs, 3/6/16 holding, 4 input registers).
RegisterType table_of(uint8_t fc)
{
  switch (fc)
  {
  case 1:
  case 5:
  case 15:
    return RegisterType::Coils;
  case 2:
    return RegisterType::DiscreteInputs;
  case 4:
    return RegisterType::InputRegisters;
  default:
    return RegisterType::HoldingRegisters;
  }
}

// True for a bit table (coils, discrete inputs).
bool is_bits(RegisterType t)
{
  return t == RegisterType::Coils || t == RegisterType::DiscreteInputs;
}

// Exception response of `unit` / `fc` with `code`; its length (0 when `cap` is too small).
std::size_t exception_frame(uint8_t unit, uint8_t fc, uint8_t code, uint8_t *out, std::size_t cap)
{
  if (cap < 5)
  {
    return 0;
  }
  out[0] = unit;
  out[1] = static_cast<uint8_t>(fc | kExceptionFlag);
  out[2] = code;
  return with_crc(out, 3);
}

// Quantity limit of a read function.
uint16_t read_limit(uint8_t fc)
{
  return fc <= 2 ? kMaxReadBits : kMaxReadRegisters;
}

// True when the CRC in the last two bytes (low byte first) matches the frame.
bool crc_ok(const uint8_t *frame, std::size_t len)
{
  return crc16(frame, len - 2) == static_cast<uint16_t>(frame[len - 2] | (frame[len - 1] << 8));
}

// Offset k >= 1 where the rest of `buf` (`len` bytes) is exactly one request with a good CRC; 0 = none.  Finds the
// master's request after a foreign reply that arrived in the same read.
std::size_t request_tail(const uint8_t *buf, std::size_t len)
{
  for (std::size_t k = 1; k + kMinFrame <= len; ++k)
  {
    const std::size_t rest = len - k;
    if (expected_request_length(buf + k, rest) == rest && crc_ok(buf + k, rest))
    {
      return k;
    }
  }
  return 0;
}

// Request layout of a function code checked against the frame length.
enum class Shape : uint8_t
{
  Unknown,   // function code the slave does not serve (exception 1)
  Fixed,     // FC 1-6, 8 bytes
  Multi,     // FC 15 / 16 with their byte count
  Malformed, // known function, wrong length
};

// Shape of `frame` (`len` >= kMinFrame).
Shape shape_of(const uint8_t *frame, std::size_t len)
{
  const uint8_t fc = frame[1];
  if (fc >= 1 && fc <= 6)
  {
    return len == kFixedRequest ? Shape::Fixed : Shape::Malformed;
  }
  if (fc != 15 && fc != 16)
  {
    return Shape::Unknown;
  }
  // The length test comes first so that byte 6 (byte count) is read only when present.
  return len >= kMultiHeader + 2 && len == kMultiHeader + 2u + frame[6] ? Shape::Multi : Shape::Malformed;
}

// Item of a single write (FC 5 / 6): `items` points at it; FC 5 maps 0xFF00 / 0x0000 to bit 1 / 0 in `one`.
// Returns exception 3 for any other FC 5 value, else 0.
uint8_t single_write_item(uint8_t fc, const uint8_t *frame, uint8_t *one, const uint8_t *&items)
{
  if (fc == 6)
  {
    items = frame + 4;
    return 0;
  }
  const uint16_t value = be16(frame + 4);
  one[0] = value == kCoilOn ? 1 : 0;
  items = one;
  return value == kCoilOn || value == kCoilOff ? 0 : kExValue;
}

// Checks of a multiple write (FC 15 / 16): quantity within the limit and matching the byte count (exception 3),
// address range inside 0..0xFFFF (exception 2); 0 when valid.
uint8_t check_multi_write(bool bits, const uint8_t *frame)
{
  const uint16_t address = be16(frame + 2);
  const uint16_t qty = be16(frame + 4);
  const uint16_t limit = bits ? kMaxWriteBits : kMaxWriteRegisters;
  const uint32_t bytes = bits ? (qty + 7u) / 8u : qty * 2u;
  if (qty == 0 || qty > limit || frame[6] != bytes)
  {
    return kExValue;
  }
  return static_cast<uint32_t>(address) + qty > 0x10000u ? kExAddress : 0;
}

// Normal read response (unit, fc, byte count, data, CRC) into `out`; Malformed when `cap` is too small.
ServeResult read_reply(uint8_t unit, uint8_t fc, const uint8_t *data, std::size_t data_len, uint8_t *out,
                       std::size_t cap, std::size_t &out_len)
{
  if (cap < 3 + data_len + 2)
  {
    return ServeResult::Malformed;
  }
  out[0] = unit;
  out[1] = fc;
  out[2] = static_cast<uint8_t>(data_len);
  for (std::size_t i = 0; i < data_len; ++i)
  {
    out[3 + i] = data[i];
  }
  out_len = with_crc(out, 3 + data_len);
  return ServeResult::Reply;
}

// Normal write response: FC 5 / 6 echo the request, FC 15 / 16 echo address and quantity (bytes 2-5 either way).
// Malformed when `cap` is too small.
ServeResult write_reply(const uint8_t *frame, uint8_t *out, std::size_t cap, std::size_t &out_len)
{
  if (cap < kFixedRequest)
  {
    return ServeResult::Malformed;
  }
  for (std::size_t i = 0; i < 6; ++i)
  {
    out[i] = frame[i];
  }
  out_len = with_crc(out, 6);
  return ServeResult::Reply;
}

} // namespace

// Storage of the caller; the queue starts empty and no entry is marked queued.
void SlaveMap::init(SlaveRegister *entries, uint16_t *queue, uint16_t count)
{
  entries_ = entries;
  queue_ = queue;
  count_ = entries != nullptr && queue != nullptr ? count : 0;
  head_ = 0;
  size_ = 0;
  for (uint16_t i = 0; i < count_; ++i)
  {
    entries_[i].queued = false;
  }
}

// First entry in map order of `unit` (any unit for the broadcast 0) and `type` covering `address`; `offset` is the
// register inside it.
SlaveRegister *SlaveMap::find(uint8_t unit, RegisterType type, uint16_t address, uint8_t &offset)
{
  for (uint16_t i = 0; i < count_; ++i)
  {
    SlaveRegister &e = entries_[i];
    const uint32_t end = static_cast<uint32_t>(e.address) + (is_bits(e.type) ? 1u : e.count);
    if ((unit == kBroadcast || e.unit == unit) && e.type == type && address >= e.address && address < end)
    {
      offset = static_cast<uint8_t>(address - e.address);
      return &e;
    }
  }
  return nullptr;
}

// True when an entry has DeviceAddress `unit` (Z-538: the slave answers each unit of its objects).
bool SlaveMap::unit_known(uint8_t unit) const
{
  for (uint16_t i = 0; i < count_; ++i)
  {
    if (entries_[i].unit == unit)
    {
      return true;
    }
  }
  return false;
}

// Data of a read: bits packed LSB first, registers big endian.  Exception 2 when an address has no entry (Z-538).
uint8_t SlaveMap::read(uint8_t unit, RegisterType type, uint16_t address, uint16_t qty, uint8_t *data)
{
  const bool bits = is_bits(type);
  for (uint16_t i = 0; i < qty; ++i)
  {
    uint8_t off = 0;
    const SlaveRegister *e = find(unit, type, static_cast<uint16_t>(address + i), off);
    if (e == nullptr)
    {
      return kExAddress;
    }
    if (bits)
    {
      if ((e->regs[0] & 1u) != 0)
      {
        data[i / 8] = static_cast<uint8_t>(data[i / 8] | (1u << (i % 8)));
      }
      continue;
    }
    data[i * 2] = static_cast<uint8_t>(e->regs[off] >> 8);
    data[i * 2 + 1] = static_cast<uint8_t>(e->regs[off] & 0xFF);
  }
  return 0;
}

// Queues `e` once (its registers are read when taken).
void SlaveMap::push(SlaveRegister &e)
{
  if (e.queued || count_ == 0)
  {
    return;
  }
  e.queued = true;
  queue_[(head_ + size_) % count_] = static_cast<uint16_t>(&e - entries_);
  ++size_;
}

// A write of `qty` items from `data` (bits packed LSB first, or registers big endian).  `dry` only checks: exception
// 2 when an address has no entry or a multi-register entry is covered only in part (Z-538).  Otherwise the items are
// stored and the entries whose registers changed are queued.
uint8_t SlaveMap::write(uint8_t unit, RegisterType type, uint16_t address, uint16_t qty, const uint8_t *data,
                        bool bits, bool dry)
{
  const uint32_t end = static_cast<uint32_t>(address) + qty;
  for (uint16_t i = 0; i < qty; ++i)
  {
    // The broadcast writes every unit's entry at the address, so each matching entry is visited.
    for (uint16_t k = 0; k < count_; ++k)
    {
      SlaveRegister &e = entries_[k];
      const uint16_t a = static_cast<uint16_t>(address + i);
      const uint32_t e_end = static_cast<uint32_t>(e.address) + (bits ? 1u : e.count);
      if ((unit != kBroadcast && e.unit != unit) || e.type != type || a < e.address || a >= e_end)
      {
        continue;
      }
      uint8_t off = 0;
      // Only the first entry of a unit serves an address (map order).
      if (find(e.unit, type, a, off) != &e)
      {
        continue;
      }
      if (dry)
      {
        if (e.address < address || e_end > end)
        {
          return kExAddress;
        }
        continue;
      }
      const uint16_t v = bits ? static_cast<uint16_t>((data[i / 8] >> (i % 8)) & 1u) : be16(data + i * 2);
      if (e.regs[off] != v)
      {
        e.regs[off] = v;
        push(e);
      }
    }
    uint8_t off = 0;
    if (dry && find(unit, type, static_cast<uint16_t>(address + i), off) == nullptr)
    {
      return kExAddress;
    }
  }
  return 0;
}

// CRC, unit, function, then the request of each function code; writes checked before they are applied.
ServeResult SlaveMap::serve(const uint8_t *frame, std::size_t len, uint8_t *out, std::size_t cap,
                            std::size_t &out_len, uint8_t &exception)
{
  out_len = 0;
  exception = 0;
  if (len < kMinFrame || len > kMaxAdu)
  {
    return ServeResult::Malformed;
  }
  if (!crc_ok(frame, len))
  {
    return ServeResult::Crc;
  }
  const uint8_t unit = frame[0];
  const uint8_t fc = frame[1];
  const bool broadcast = unit == kBroadcast;
  if (!broadcast && !unit_known(unit))
  {
    return ServeResult::Foreign;
  }
  const Shape shape = shape_of(frame, len);
  if (shape == Shape::Malformed)
  {
    return ServeResult::Malformed;
  }
  uint8_t data[kMaxData] = {};
  std::size_t data_len = 0;
  if (shape == Shape::Unknown)
  {
    exception = kExFunction;
  }
  else if (fc <= 4)
  {
    if (broadcast)
    {
      // A read has no broadcast form; the request is ignored.
      return ServeResult::Silent;
    }
    exception = serve_read(unit, fc, frame, data, data_len);
  }
  else
  {
    exception = serve_write(unit, fc, frame);
  }
  if (broadcast)
  {
    return ServeResult::Silent;
  }
  if (exception != 0)
  {
    out_len = exception_frame(unit, fc, exception, out, cap);
    return ServeResult::Reply;
  }
  return fc <= 4 ? read_reply(unit, fc, data, data_len, out, cap, out_len) : write_reply(frame, out, cap, out_len);
}

// Read request FC 1-4 of `frame`: quantity (exception 3) and address range (exception 2) checked, then the data
// into `data` / `data_len`. Returns the exception code, 0 on success.
uint8_t SlaveMap::serve_read(uint8_t unit, uint8_t fc, const uint8_t *frame, uint8_t *data, std::size_t &data_len)
{
  const uint16_t address = be16(frame + 2);
  const uint16_t qty = be16(frame + 4);
  if (qty == 0 || qty > read_limit(fc))
  {
    return kExValue;
  }
  if (static_cast<uint32_t>(address) + qty > 0x10000u)
  {
    return kExAddress;
  }
  data_len = fc <= 2 ? (qty + 7u) / 8u : qty * 2u;
  return read(unit, table_of(fc), address, qty, data);
}

// Write request FC 5 / 6 / 15 / 16 of `frame`: request checks, then a dry run over the map (exception 2 before any
// register changes), then the write itself. Returns the exception code, 0 when applied.
uint8_t SlaveMap::serve_write(uint8_t unit, uint8_t fc, const uint8_t *frame)
{
  const bool bits = fc == 5 || fc == 15;
  const bool single = fc == 5 || fc == 6;
  uint8_t one[2] = {};
  const uint8_t *items = frame + kMultiHeader;
  const uint8_t check = single ? single_write_item(fc, frame, one, items) : check_multi_write(bits, frame);
  if (check != 0)
  {
    return check;
  }
  const RegisterType type = table_of(fc);
  const uint16_t address = be16(frame + 2);
  const uint16_t n = single ? 1 : be16(frame + 4);
  const uint8_t dry = write(unit, type, address, n, items, bits, true);
  if (dry != 0)
  {
    return dry;
  }
  write(unit, type, address, n, items, bits, false);
  return 0;
}

// Lua SetValue: no queue entry (only a master's write is an event).
bool SlaveMap::set(uint16_t index, const uint16_t *regs)
{
  if (index >= count_)
  {
    return false;
  }
  SlaveRegister &e = entries_[index];
  for (uint8_t i = 0; i < e.count && i < 4; ++i)
  {
    e.regs[i] = regs[i];
  }
  return true;
}

// FIFO; the entry may be queued again by the next write.
bool SlaveMap::take(uint16_t &index, uint16_t *regs)
{
  if (size_ == 0)
  {
    return false;
  }
  index = queue_[head_];
  head_ = static_cast<uint16_t>((head_ + 1) % count_);
  --size_;
  SlaveRegister &e = entries_[index];
  e.queued = false;
  for (uint8_t i = 0; i < 4; ++i)
  {
    regs[i] = e.regs[i];
  }
  return true;
}

// Fixed requests are 8 bytes; FC 15 / 16 carry their byte count in byte 6.
std::size_t expected_request_length(const uint8_t *buf, std::size_t len)
{
  if (len < 2)
  {
    return 0;
  }
  const uint8_t fc = buf[1];
  if (fc >= 1 && fc <= 6)
  {
    return kFixedRequest;
  }
  if ((fc == 15 || fc == 16) && len >= kMultiHeader)
  {
    return kMultiHeader + 2u + buf[6];
  }
  return 0;
}

// Frame and echo cleared.
void SlaveReceiver::reset()
{
  len_ = 0;
  frame_len_ = 0;
  overflow_ = false;
  echo_len_ = 0;
  echo_pos_ = 0;
}

// One byte into the frame; an overflow drops the frame up to the next silence.
void SlaveReceiver::append(uint8_t byte)
{
  if (len_ >= sizeof buf_)
  {
    overflow_ = true;
    len_ = 0;
    return;
  }
  if (!overflow_)
  {
    buf_[len_++] = byte;
  }
}

// The matched part of the echo was the start of a request: its bytes go in front of the frame.
void SlaveReceiver::restore_echo()
{
  const std::size_t n = echo_pos_;
  echo_len_ = 0;
  echo_pos_ = 0;
  if (n == 0)
  {
    return;
  }
  uint8_t tail[kMaxAdu];
  const std::size_t keep = len_ + n <= sizeof buf_ ? len_ : sizeof buf_ - n;
  for (std::size_t i = 0; i < keep; ++i)
  {
    tail[i] = buf_[i];
  }
  len_ = 0;
  for (std::size_t i = 0; i < n; ++i)
  {
    append(echo_[i]);
  }
  for (std::size_t i = 0; i < keep; ++i)
  {
    append(tail[i]);
  }
}

// Echo bytes first while they match; a mismatch restores the matched part.
void SlaveReceiver::push(const uint8_t *data, std::size_t n, uint32_t now_us)
{
  if (n == 0)
  {
    return;
  }
  last_us_ = now_us;
  for (std::size_t i = 0; i < n; ++i)
  {
    if (echo_pos_ < echo_len_)
    {
      if (data[i] == echo_[echo_pos_])
      {
        ++echo_pos_;
        if (echo_pos_ == echo_len_)
        {
          echo_len_ = 0;
          echo_pos_ = 0;
        }
        continue;
      }
      restore_echo();
    }
    append(data[i]);
  }
}

// Complete by length at once when its CRC checks (a foreign reply that only looks like a request does not); otherwise
// after t3.5 of silence, with the request tail search when the whole buffer fails the CRC.
bool SlaveReceiver::ready(uint32_t now_us, const SerialParams &s)
{
  const std::size_t need = overflow_ ? 0 : expected_request_length(buf_, len_);
  if (need != 0 && len_ >= need && crc_ok(buf_, need))
  {
    frame_len_ = need;
    return true;
  }
  if ((len_ == 0 && echo_pos_ == 0 && !overflow_) || now_us - last_us_ < timing(s).t35_us)
  {
    return false;
  }
  restore_echo();
  if (overflow_)
  {
    overflow_ = false;
    len_ = 0;
    return false;
  }
  if (len_ >= kMinFrame && !crc_ok(buf_, len_))
  {
    const std::size_t k = request_tail(buf_, len_);
    for (std::size_t i = 0; k != 0 && i + k < len_; ++i)
    {
      buf_[i] = buf_[i + k];
    }
    len_ -= k;
  }
  frame_len_ = len_;
  return len_ != 0;
}

// Bytes after the frame move to the front.
void SlaveReceiver::consume()
{
  const std::size_t rest = len_ > frame_len_ ? len_ - frame_len_ : 0;
  for (std::size_t i = 0; i < rest; ++i)
  {
    buf_[i] = buf_[frame_len_ + i];
  }
  len_ = rest;
  frame_len_ = 0;
}

// Remembered up to kMaxAdu bytes.
void SlaveReceiver::expect_echo(const uint8_t *frame, std::size_t n)
{
  echo_len_ = n <= sizeof echo_ ? n : sizeof echo_;
  echo_pos_ = 0;
  for (std::size_t i = 0; i < echo_len_; ++i)
  {
    echo_[i] = frame[i];
  }
}

} // namespace modbus_rtu
