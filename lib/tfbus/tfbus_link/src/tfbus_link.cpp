// TF-Bus link of one module (tfbus_link.h): byte feed, flavor dispatch, poll, reset, contact and the steps shared by
// the flavors (PING, serial, RESET, version, SEEK, STATUS, records, SETLOCADDR address rule, sending).
#include "tfbus_link.h"

#include "tfbus_reply.h"

namespace tfbus::link
{

namespace
{

// Bytes of the serial number in a request payload.
constexpr uint8_t kSerialLen = 4;

}  // namespace

// Unaddressed link with stopped timers.
Link::Link(uint32_t serial, const Identity &identity, Module &module, ReplySink &sink, uint32_t now_ms) noexcept
    : serial_(serial), identity_(identity), module_(module), sink_(sink), framer_(identity.flavor),
      dispatch_ms_(now_ms), tick0_ms_(now_ms)
{
}

// Feeds the framer; the SmartPanel receive activity of the byte goes to the model first (`tfb_rx_byte` calls
// `prox_invalidate` before it dispatches), then a complete frame is kept as the last frame and goes to on_frame,
// unless more received bytes wait behind it: then it is stale and dropped (A-119 extension, Z-837).
Outcome Link::on_byte(uint8_t byte, uint32_t now_ms, bool more_pending) noexcept
{
  const bool complete = framer_.push(byte, now_ms, last_frame_);
  if (framer_.rx_activity())
  {
    module_.on_rx_activity();
  }
  if (!complete)
  {
    return Outcome{};
  }
  if (more_pending)
  {
    Outcome stale;
    stale.frame = true;
    stale.stale = true;
    return stale;
  }
  return on_frame(last_frame_, now_ms);
}

// Hands the frame to the flavor's rules.
Outcome Link::on_frame(const Frame &frame, uint32_t now_ms) noexcept
{
  Outcome out;
  out.frame = true;
  switch (identity_.flavor)
  {
  case Flavor::Io8:
    io8_frame(frame, now_ms, out);
    break;
  case Flavor::Dfm:
    dfm_frame(frame, now_ms, out);
    break;
  case Flavor::SmartPanel:
    sp_frame(frame, now_ms, out);
    break;
  }
  return out;
}

// IO8 address loss (`tfb_poll` 0x2458: the time restarts at the loss), SmartPanel receive reset, SEEK reply.
bool Link::poll(uint32_t now_ms) noexcept
{
  if (identity_.flavor == Flavor::Io8 && now_ms - dispatch_ms_ > kIo8AddressLossMs)
  {
    dispatch_ms_ = now_ms;
    framer_.reset();
    set_address(kUnassigned);
  }
  framer_.poll(now_ms);
  if (!seek_.expired(now_ms))
  {
    return false;
  }
  Frame reply;
  build_seek_reply(serial_, identity_, reply);
  sink_.send(reply);
  return true;
}

// The earliest of the three poll() deadlines; the IO8 loss fires once now - dispatch > 10000 (elapsed 10001).
uint32_t Link::ms_to_next_poll(uint32_t now_ms) const noexcept
{
  uint32_t next = seek_.ms_until_due(now_ms);
  const uint32_t rx_reset = framer_.ms_until_reset(now_ms);
  if (rx_reset < next)
  {
    next = rx_reset;
  }
  if (identity_.flavor == Flavor::Io8)
  {
    const uint32_t elapsed = now_ms - dispatch_ms_;
    const uint32_t loss = elapsed > kIo8AddressLossMs ? 0 : kIo8AddressLossMs + 1 - elapsed;
    if (loss < next)
    {
      next = loss;
    }
  }
  return next;
}

// Power-on state of the module.
void Link::reset(uint32_t now_ms) noexcept
{
  framer_.reset();
  seek_.reset();
  set_address(kUnassigned);
  has_contact_ = false;
  contact_ms_ = now_ms;
  dispatch_ms_ = now_ms;
  tick0_ms_ = now_ms;
}

// Time since the last contact.
uint32_t Link::ms_since_contact(uint32_t now_ms) const noexcept
{
  return has_contact_ ? now_ms - contact_ms_ : kNoContact;
}

// PING 0x01, serial 0x05, RESET 0x07, GET_VER 0xF9: the same in every flavor.  Returns false for other codes.
bool Link::common_request(uint8_t code, Outcome &out) noexcept
{
  Frame reply;
  switch (code)
  {
  case kCodePing:
    send_ack(out);
    return true;
  case kCodeGetSerial:
    build_serial(serial_, reply);
    send(reply, out);
    return true;
  case kCodeReset:
    out.reset_request = true;
    return true;
  case kCodeGetVersion:
    build_version(identity_, reply);
    send(reply, out);
    return true;
  default:
    return false;
  }
}

// One model call and at most one reply per record; unknown types are skipped (IO8 0x4648, DFM 0x2c5a).
void Link::records(const Frame &frame, Outcome &out) noexcept
{
  RecordIterator it(frame);
  Record record{};
  while (it.next(record))
  {
    const RecordResult result = module_.on_record(record);
    if (result == RecordResult::Unknown)
    {
      continue;
    }
    out.dispatched = true;
    if (result == RecordResult::Ack)
    {
      send_ack(out);
    }
    else if (result == RecordResult::Nack)
    {
      send_nack(out);
    }
  }
}

// SEEK: timer started only while unaddressed; the SEEK itself is CLU contact in every flavor (IO8 0x2170
// `dl_clu_alive`, SP 0xd6ce `link_on_clu_frame` after `tfb_schedule_seek_reply`; DFM takes contact on every frame
// anyway).  A model restart on that contact clears the timer through the owner's reset().
void Link::seek(uint32_t now_ms, Outcome &out) noexcept
{
  out.seek_scheduled =
      seek_.on_seek(identity_.flavor, serial_, now_ms, now_ms - tick0_ms_, address_ == kUnassigned);
  contact(now_ms, out);
}

// STATUS / FORCE_GET_STATUS through the model; IO8 takes contact when the reply is sent (`proto_send_status`
// 0x2256), the SmartPanel on the request itself (`tfb_req04_status` 0xd6b8).
void Link::status(bool force, Outcome &out, uint32_t now_ms, bool contact_on_reply) noexcept
{
  Frame reply;
  if (!module_.on_status(force, reply))
  {
    return;
  }
  send(reply, out);
  if (contact_on_reply)
  {
    contact(now_ms, out);
  }
}

// Type-only request to the model at now_ms; its reply, if any, is sent.
void Link::model_request(const Frame &frame, uint32_t now_ms, Outcome &out) noexcept
{
  Frame reply;
  if (module_.on_request(frame.code(), frame.payload(), frame.payload_len(), now_ms, reply))
  {
    send(reply, out);
  }
}

// True when the 4 bytes are the own serial number (little endian).
bool Link::own_serial(const uint8_t *bytes) const noexcept
{
  uint32_t v = 0;
  for (uint8_t i = 0; i < kSerialLen; ++i)
  {
    v |= static_cast<uint32_t>(bytes[i]) << (8U * i);
  }
  return v == serial_;
}

// Own address or broadcast.
bool Link::own_or_broadcast(const Frame &frame) const noexcept
{
  return frame.addr() == address_ || frame.addr() == kBroadcast;
}

// New own address; the SmartPanel framer filters on it.
void Link::set_address(uint8_t address) noexcept
{
  address_ = address;
  framer_.set_own_address(address);
}

// Sends one frame and counts it.
void Link::send(const Frame &frame, Outcome &out) noexcept
{
  sink_.send(frame);
  ++out.replies;
}

// Sends ACK.
void Link::send_ack(Outcome &out) noexcept
{
  Frame f;
  build_ack(f);
  send(f, out);
}

// Sends NACK.
void Link::send_nack(Outcome &out) noexcept
{
  Frame f;
  build_nack(f);
  send(f, out);
}

// Takes the time of a CLU contact (like `link_on_clu_frame`, before the state change) and asks the model whether
// it restarts; a restart is returned to the caller, which then sends nothing more, and flagged in the outcome.
bool Link::contact(uint32_t now_ms, Outcome &out) noexcept
{
  has_contact_ = true;
  contact_ms_ = now_ms;
  if (!module_.on_contact(now_ms))
  {
    return false;
  }
  out.reset_request = true;
  return true;
}

}  // namespace tfbus::link
