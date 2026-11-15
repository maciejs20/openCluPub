// IO8 link rules (tfbus_link.h), IO_MODULE_DIN_8 2.0.2: `TfBus__dispatch` 0x3758 (own address or broadcast, handler
// found -> frame-ok time for the address loss), the handler table `ReqTable__payload_len` 0x452E, records only in
// 0xF0 (`HwObjTable__dispatch` 0x4648).  Codes of the known list without a handler are framed and get no reply.
#include "tfbus_link.h"

#include "tfbus_reply.h"

namespace tfbus::link
{

// Address filter, records or a handler, then the address-loss time of a dispatched frame.
void Link::io8_frame(const Frame &frame, uint32_t now_ms, Outcome &out) noexcept
{
  if (!own_or_broadcast(frame))
  {
    return;
  }
  if (frame.code() == kCodeRecords)
  {
    records(frame, out);
  }
  else if (table_len(kIo8Handlers, frame.code()) >= 0)
  {
    out.dispatched = true;
    if (!common_request(frame.code(), out))
    {
      io8_request(frame, now_ms, out);
    }
  }
  if (out.dispatched)
  {
    dispatch_ms_ = now_ms;
  }
}

// IO8 handlers beyond the common ones.
void Link::io8_request(const Frame &frame, uint32_t now_ms, Outcome &out) noexcept
{
  const uint8_t *p = frame.payload();
  Frame reply;
  switch (frame.code())
  {
  case kCodeSetLocAddr:
    // `proto_req_setlocaddr` 0x221E: other SN silent; address 0/FF NACK; else set, ACK and contact.
    if (!own_serial(p))
    {
      return;
    }
    if (p[4] == kReplyAddress || p[4] == kBroadcast)
    {
      send_nack(out);
      return;
    }
    set_address(p[4]);
    send_ack(out);
    contact(now_ms, out);
    return;
  case kCodeCheckSerial:
    // `proto_req_check_sn` 0x2146 compares the 4 bytes after the code, but the table length is 0: those are the
    // XOR and the cleared buffer bytes, so a real serial never matches (stale tail bytes: deviation I-37, Z-816).
    if (own_serial(p))
    {
      build_serial(serial_, reply);
      send(reply, out);
    }
    return;
  case kCodeStatus:
  case kCodeForceGetStatus:
    status(frame.code() == kCodeForceGetStatus, out, now_ms, true);
    return;
  case kCodeSeek:
    seek(now_ms, out);
    return;
  case kCodeVoltageType:
  case kCodeForceAsk:
    // 0x19 `proto_req_voltage_type` and 0x2A `proto_req_forceask` 0x22EE: ACK only.
    send_ack(out);
    return;
  case kCodeDlEvent:
    module_.on_dl_event(static_cast<uint16_t>(p[0] | (p[1] << 8U)), p[2]);
    return;
  default:
    // 0xFD: silent (no boot mode, spec I-33).
    return;
  }
}

}  // namespace tfbus::link
