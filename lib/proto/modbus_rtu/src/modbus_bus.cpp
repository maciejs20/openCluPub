// Bus-side logic of the RS485 Modbus master (see modbus_bus.h): request queue, statistics and the owner's decisions.

#include "modbus_bus.h"

namespace modbus_rtu
{
namespace
{

// True when ticket `a` was issued before `b` (wrapping counter).
bool older(uint32_t a, uint32_t b)
{
  return static_cast<int32_t>(a - b) < 0;
}

} // namespace

// Every slot Free; the ticket counter keeps counting so an old ticket never matches a new job.
void BusQueue::init(Slot *slots, uint8_t cap)
{
  slots_ = slots;
  cap_ = slots != nullptr ? cap : 0;
  for (uint8_t i = 0; i < cap_; ++i)
  {
    slots_[i].state = SlotState::Free;
    slots_[i].ticket = 0;
  }
}

// First free slot; the ticket skips 0 on wrap.
SubmitResult BusQueue::submit(const Job &job, uint32_t &ticket)
{
  if (cap_ == 0)
  {
    return SubmitResult::NoBus;
  }
  if (!request_valid(job.request))
  {
    return SubmitResult::Invalid;
  }
  for (uint8_t i = 0; i < cap_; ++i)
  {
    Slot &s = slots_[i];
    if (s.state != SlotState::Free)
    {
      continue;
    }
    s.state = SlotState::Queued;
    s.ticket = next_ticket_;
    s.job = job;
    s.result = Result{};
    ticket = s.ticket;
    next_ticket_ = next_ticket_ + 1 == 0 ? 1 : next_ticket_ + 1;
    return SubmitResult::Ok;
  }
  return SubmitResult::Full;
}

// FIFO by ticket; nothing while a job is active (one transaction in flight per bus).
Slot *BusQueue::next()
{
  Slot *best = nullptr;
  for (uint8_t i = 0; i < cap_; ++i)
  {
    Slot &s = slots_[i];
    if (s.state == SlotState::Active)
    {
      return nullptr;
    }
    if (s.state == SlotState::Queued && (best == nullptr || older(s.ticket, best->ticket)))
    {
      best = &s;
    }
  }
  if (best != nullptr)
  {
    best->state = SlotState::Active;
  }
  return best;
}

// Only the active slot of `ticket`.
void BusQueue::complete(uint32_t ticket, const Result &result, uint32_t now_ms)
{
  Slot *s = find(ticket);
  if (s == nullptr || s->state != SlotState::Active)
  {
    return;
  }
  s->result = result;
  s->done_ms = now_ms;
  s->state = SlotState::Done;
}

// Done -> copy and free; Queued / Active -> pending.
TakeResult BusQueue::take(uint32_t ticket, Result &out)
{
  Slot *s = find(ticket);
  if (s == nullptr)
  {
    return TakeResult::Unknown;
  }
  if (s->state != SlotState::Done)
  {
    return TakeResult::Pending;
  }
  out = s->result;
  s->state = SlotState::Free;
  return TakeResult::Done;
}

// The active job cannot be withdrawn from the wire; its result expires.
bool BusQueue::cancel(uint32_t ticket)
{
  Slot *s = find(ticket);
  if (s == nullptr || s->state == SlotState::Active)
  {
    return false;
  }
  s->state = SlotState::Free;
  return true;
}

// Wrap-safe age.
void BusQueue::expire(uint32_t now_ms, uint32_t keep_ms)
{
  for (uint8_t i = 0; i < cap_; ++i)
  {
    Slot &s = slots_[i];
    if (s.state == SlotState::Done && now_ms - s.done_ms >= keep_ms)
    {
      s.state = SlotState::Free;
    }
  }
}

// Queued and Active become Done with Aborted.
void BusQueue::abort_all(uint32_t now_ms)
{
  for (uint8_t i = 0; i < cap_; ++i)
  {
    Slot &s = slots_[i];
    if (s.state == SlotState::Queued || s.state == SlotState::Active)
    {
      s.result = Result{};
      s.result.error = TxError::Aborted;
      s.done_ms = now_ms;
      s.state = SlotState::Done;
    }
  }
}

// Queued + Active.
uint8_t BusQueue::in_flight() const
{
  uint8_t n = 0;
  for (uint8_t i = 0; i < cap_; ++i)
  {
    n = static_cast<uint8_t>(n + (slots_[i].state == SlotState::Queued || slots_[i].state == SlotState::Active));
  }
  return n;
}

// Slot of a live ticket (not Free); ticket 0 never matches.
Slot *BusQueue::find(uint32_t ticket)
{
  for (uint8_t i = 0; ticket != 0 && i < cap_; ++i)
  {
    if (slots_[i].state != SlotState::Free && slots_[i].ticket == ticket)
    {
      return &slots_[i];
    }
  }
  return nullptr;
}

// One frame out.
void stats_sent(BusStats &s)
{
  ++s.tx_frames;
}

// A valid frame (normal or exception) counts as received; every error except Aborted is the last error.
void stats_result(BusStats &s, TxError e, uint8_t unit, uint32_t now_ms)
{
  switch (e)
  {
  case TxError::None:
    ++s.rx_frames;
    return;
  case TxError::Aborted:
    return;
  case TxError::Exception:
    ++s.rx_frames;
    ++s.exceptions;
    break;
  case TxError::Timeout:
    ++s.timeouts;
    break;
  case TxError::Crc:
    ++s.crc_errors;
    break;
  case TxError::Frame:
  case TxError::Length:
  case TxError::Function:
    ++s.frame_errors;
    break;
  }
  s.last_error = e;
  s.last_error_ms = now_ms;
  s.last_device = unit;
}

// Slave counterpart of stats_result; the reply frame itself is counted by stats_sent.  A frame of another unit
// (Foreign: another slave's traffic on the line) is not counted and does not change last_device.
void stats_served(BusStats &s, ServeResult r, uint8_t exception, uint8_t unit, uint32_t now_ms)
{
  switch (r)
  {
  case ServeResult::Foreign:
    return;
  case ServeResult::Reply:
  case ServeResult::Silent:
    ++s.rx_frames;
    if (exception == 0)
    {
      return;
    }
    ++s.exceptions;
    s.last_error = TxError::Exception;
    break;
  case ServeResult::Crc:
    ++s.crc_errors;
    s.last_error = TxError::Crc;
    break;
  case ServeResult::Malformed:
    ++s.frame_errors;
    s.last_error = TxError::Frame;
    break;
  }
  s.last_error_ms = now_ms;
  s.last_device = unit;
}

// Whole seconds.
uint32_t stats_error_age_s(const BusStats &s, uint32_t now_ms)
{
  return s.last_error == TxError::None ? 0 : (now_ms - s.last_error_ms) / 1000u;
}

// API names.
const char *bus_state_name(BusState s)
{
  switch (s)
  {
  case BusState::Off: return "off";
  case BusState::Ok: return "ok";
  case BusState::DriverError: return "driver_error";
  case BusState::PinConflict: return "pin_conflict";
  }
  return "off";
}

// Disabled first: a disabled bus takes no pins, so it has no conflict to show.
BusState bus_state(bool enabled, bool conflict, bool driver_ok)
{
  if (!enabled)
  {
    return BusState::Off;
  }
  if (conflict)
  {
    return BusState::PinConflict;
  }
  return driver_ok ? BusState::Ok : BusState::DriverError;
}

// Any field.
bool port_changed(const PortConfig &a, const PortConfig &b)
{
  return a.enabled != b.enabled || a.uart != b.uart || a.tx != b.tx || a.rx != b.rx || a.de != b.de;
}

// Without DE the transceiver's receiver may stay on while sending.
bool echo_possible(const PortConfig &p)
{
  return p.de == kNoPin;
}

// Each differing field; everything when nothing was applied yet.
uint8_t serial_changes(const SerialParams &last, bool last_valid, const SerialParams &next)
{
  if (!last_valid)
  {
    return kSetBaud | kSetParity | kSetStop;
  }
  return static_cast<uint8_t>((last.baud != next.baud ? kSetBaud : 0) | (last.parity != next.parity ? kSetParity : 0) |
                              (last.stop != next.stop ? kSetStop : 0));
}

// Wrap-safe microseconds; the extra characters are added to t3.5 (Z-532: whether the GATE adds or replaces is open).
bool gap_elapsed(uint32_t now_us, uint32_t last_us, const SerialParams &s, uint8_t extra_chars)
{
  const Timing t = timing(s);
  return now_us - last_us >= t.t35_us + static_cast<uint32_t>(extra_chars) * t.char_us;
}

} // namespace modbus_rtu
