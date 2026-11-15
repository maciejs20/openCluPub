// DFM link rules (tfbus_link.h), DIGITAL_IN_FM 1.1.4 / DIGITAL_INPUT_MINI_FM: `tfb_rx_parse` 0x40e4 (frame callback
// = CLU contact for every valid frame to any address, dispatch only for the own address or broadcast), records in
// 0xF0 and 0x10 (`map_obj_dispatch` 0x2c5a).  Codes of the known list without a handler get no reply.
#include "tfbus_link.h"

#include "tfbus_reply.h"

namespace tfbus::link
{

// Contact on every frame but 0xF1, then address filter, records or a handler; a model restart on the contact ends
// the frame.
void Link::dfm_frame(const Frame &frame, uint32_t now_ms, Outcome &out) noexcept
{
  if (frame.code() != kCodeDlEvent && contact(now_ms, out))
  {
    return;
  }
  if (!own_or_broadcast(frame))
  {
    return;
  }
  if (frame.code() == kCodeRecords || frame.code() == kCodeRecordsAlt)
  {
    records(frame, out);
    return;
  }
  if (common_request(frame.code(), out))
  {
    out.dispatched = true;
    return;
  }
  dfm_request(frame, now_ms, out);
}

// DFM handlers beyond the common ones.
void Link::dfm_request(const Frame &frame, uint32_t now_ms, Outcome &out) noexcept
{
  const uint8_t *p = frame.payload();
  Frame reply;
  out.dispatched = true;
  switch (frame.code())
  {
  case kCodeSetLocAddr:
    // `proto_h_setlocaddr` 0x455c: other SN silent; address 0/FF NACK; else set and reply the hub record or ACK.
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
    if (module_.hub())
    {
      build_hub_record(serial_, reply);
      send(reply, out);
      return;
    }
    send_ack(out);
    return;
  case kCodeStatus:
  case kCodeForceGetStatus:
    status(frame.code() == kCodeForceGetStatus, out, now_ms, false);
    return;
  case kCodeSeek:
    seek(now_ms, out);
    return;
  case kCodeForceAsk:
    // `proto_h_forceask` 0x2e0e: mark every value changed, then ACK.
    module_.on_forceask();
    send_ack(out);
    return;
  case kCodeOneWireDisc:
    model_request(frame, now_ms, out);
    return;
  default:
    // 0xF1 framed and ignored, 0xFD silent (spec I-33), other known-list codes: no handler.
    out.dispatched = false;
    return;
  }
}

}  // namespace tfbus::link
