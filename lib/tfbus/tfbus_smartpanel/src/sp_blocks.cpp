// SmartPanel status blocks A, B, C (tfbus_smartpanel.h; SMART_PANEL_FM_4 7.0.6 `tfbus.c`): the queue functions that
// fill them, the STATUS reply that sends one of them (priority C > B > A, ACK when none is pending) and the block C
// busy test of the thermostat thread.  13 bytes per block; byte 10 bits 7..5 hold the block type.
#include "tfbus_smartpanel.h"

#include "tfbus_reply.h"

namespace tfbus::smartpanel
{

namespace
{

// Byte 10 of a block: bits 7..5 the type, bits 4..0 the gesture bits of block A.
constexpr std::size_t kTypeByte = 10;
constexpr uint8_t kTypeMask = 0xE0;
constexpr uint8_t kLowMask = 0x1F;
// Block types: 3 object request (0x60), 4 display event (0x80); block B kinds 1, 2, 5 (`tfb_queue_page_event`).
constexpr uint8_t kTypeObjectRequest = 0x60;
constexpr uint8_t kTypeDisplay = 0x80;
constexpr uint8_t kKindPageShown = 1;
constexpr uint8_t kKindDraw = 2;
constexpr uint8_t kKindThermClick = 5;

// Writes a little-endian 16-bit value at `at`.
void put16(std::array<uint8_t, detail::kBlockLen> &b, std::size_t at, uint16_t v) noexcept
{
  b[at] = static_cast<uint8_t>(v);
  b[at + 1] = static_cast<uint8_t>(v >> 8);
}

}  // namespace

// `tfb_send_status` 0x6944: block C (its byte 10 and flag cleared), else B or A (that block's bytes 0..3 and 10 and
// flag cleared), else ACK.  The reply is `AA 00 0E <13 B> XOR`.
bool Model::on_status(bool, link::Frame &reply) noexcept
{
  std::array<uint8_t, detail::kBlockLen> data{};
  if (pend_c_)
  {
    data = blk_c_;
    blk_c_[kTypeByte] = 0;
    pend_c_ = false;
  }
  else if (pend_b_ || pend_a_)
  {
    std::array<uint8_t, detail::kBlockLen> &blk = pend_b_ ? blk_b_ : blk_a_;
    (pend_b_ ? pend_b_ : pend_a_) = false;
    data = blk;
    blk[0] = 0;
    blk[1] = 0;
    blk[kTypeByte] = 0;
    blk[2] = 0;
    blk[3] = 0;
  }
  else
  {
    link::build_ack(reply);
    return true;
  }
  return link::build_data(data.data(), static_cast<uint8_t>(data.size()), reply);
}

// The block `which` (0 A, 1 B, 2 C).
const std::array<uint8_t, detail::kBlockLen> &Model::block(int which) const noexcept
{
  if (which == 1)
  {
    return blk_b_;
  }
  return which == 2 ? blk_c_ : blk_a_;
}

// `tfb_queue_page_event` 0x6692: kinds 1, 2, 5 only; [0] p1, [1] 0, [2] p2, [3] 0, byte 10 = kind << 5 with its low
// bits kept; B pending.
void Model::queue_page_event(uint8_t p1, uint8_t p2, uint8_t kind) noexcept
{
  if (kind != kKindPageShown && kind != kKindDraw && kind != kKindThermClick)
  {
    return;
  }
  blk_b_[kTypeByte] = static_cast<uint8_t>((kind << 5) | (blk_b_[kTypeByte] & kLowMask));
  blk_b_[1] = 0;
  blk_b_[3] = 0;
  pend_b_ = true;
  blk_b_[0] = p1;
  blk_b_[2] = p2;
}

// `tfb_queue_event` 0x66e8: refused while block C byte 10 holds a type; [0] kind, [1] 0, [2] page, [3] object, [4]
// the low byte of the feature, [5] 0, [6..9] LE32 value, byte 10 type 3, [11..12] FF FF; C pending.
bool Model::queue_event(uint8_t kind, uint8_t page, uint8_t obj, uint8_t feature, uint32_t value) noexcept
{
  if ((blk_c_[kTypeByte] & kTypeMask) != 0)
  {
    return false;
  }
  blk_c_[kTypeByte] = static_cast<uint8_t>((blk_c_[kTypeByte] & kLowMask) | kTypeObjectRequest);
  blk_c_[1] = 0;
  blk_c_[5] = 0;
  blk_c_[0] = kind;
  blk_c_[2] = page;
  blk_c_[3] = obj;
  blk_c_[4] = feature;
  for (std::size_t i = 0; i < 4; ++i)
  {
    blk_c_[6 + i] = static_cast<uint8_t>(value >> (8U * i));
  }
  blk_c_[11] = 0xFF;
  blk_c_[12] = 0xFF;
  pend_c_ = true;
  return true;
}

// `tfb_queue_button_state` 0x6752: button 0 ignored; a button change clears the type bits of byte 10, sets bit
// (button - 1) of the changed mask and sets or clears it in the values; A pending.
void Model::queue_button_state(uint8_t button, uint8_t value) noexcept
{
  if (button == 0)
  {
    return;
  }
  blk_a_[kTypeByte] = static_cast<uint8_t>(blk_a_[kTypeByte] & kLowMask);
  const auto bit = static_cast<uint16_t>(1U << ((button - 1U) & 0xFFU));
  const auto mask = static_cast<uint16_t>(blk_a_[0] | (blk_a_[1] << 8));
  auto values = static_cast<uint16_t>(blk_a_[2] | (blk_a_[3] << 8));
  values = static_cast<uint16_t>(values & ~bit);
  if (value != 0)
  {
    values = static_cast<uint16_t>(values | bit);
  }
  put16(blk_a_, 0, static_cast<uint16_t>(mask | bit));
  put16(blk_a_, 2, values);
  pend_a_ = true;
}

// `tfb_queue_display_event` 0x67d6: refused while block C byte 10 holds a type; byte 10 = 0x80, [0] = 1 on / 0 off,
// the other bytes keep their values; C pending.
void Model::queue_display_event(uint8_t on) noexcept
{
  if ((blk_c_[kTypeByte] & kTypeMask) != 0)
  {
    return;
  }
  blk_c_[kTypeByte] = kTypeDisplay;
  pend_c_ = true;
  blk_c_[0] = on;
}

// `tfb_queue_gesture` 0x6814: the bits cleared, then set when `set`; A pending.
void Model::queue_gesture(uint8_t bits, bool set) noexcept
{
  blk_a_[kTypeByte] = static_cast<uint8_t>(blk_a_[kTypeByte] & ~bits);
  if (set)
  {
    blk_a_[kTypeByte] = static_cast<uint8_t>(blk_a_[kTypeByte] | bits);
  }
  pend_a_ = true;
}

// `tfb_queue_proximity` 0x6848: [11..12] ProximityValue; A pending.
void Model::queue_proximity(uint16_t value) noexcept
{
  put16(blk_a_, 11, value);
  pend_a_ = true;
}

// `tfb_queue_temperature` 0x686c: [4..5] temperature; A pending.
void Model::queue_temperature(int16_t value) noexcept
{
  put16(blk_a_, 4, static_cast<uint16_t>(value));
  pend_a_ = true;
}

// `tfb_queue_light` 0x6894: [6..7] light; A pending.
void Model::queue_light(int16_t value) noexcept
{
  put16(blk_a_, 6, static_cast<uint16_t>(value));
  pend_a_ = true;
}

// `tfb_event_block_busy` 0x692c: 0 while the link is lost, else block C byte 10.
uint8_t Model::event_block_busy() const noexcept
{
  return clu_lost_ ? 0 : blk_c_[kTypeByte];
}

}  // namespace tfbus::smartpanel
