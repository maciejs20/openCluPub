// SmartPanel link rules (tfbus_link.h), SMART_PANEL_FM_4 7.0.6 handlers of `tfb_rx_byte` 0x64d8 (the framer has
// already filtered the address).  CLU contact (`link_on_clu_frame` 0x89e4) on PING, own SETLOCADDR, STATUS and SEEK;
// a model restart on that contact (`link_set_state` 0x8990) ends the handler, so on the CLU's return after NO CLU a
// PING gets no ACK, a STATUS no reply, an own SETLOCADDR its ACK (sent before the contact) and a SEEK its timer
// cleared by the owner's reset.
#include "tfbus_link.h"

#include "tfbus_reply.h"

namespace tfbus::link
{

// SmartPanel request handlers.
void Link::sp_frame(const Frame &frame, uint32_t now_ms, Outcome &out) noexcept
{
  const uint8_t *p = frame.payload();
  Frame reply;
  out.dispatched = true;
  switch (frame.code())
  {
  case kCodePing:
    // `tfb_req01_ping` 0xd6b0: contact + ACK.
    if (!contact(now_ms, out))
    {
      send_ack(out);
    }
    return;
  case kCodeSetLocAddr:
    // `tfb_req02_setlocaddr` 0xda24 / `tfb_set_local_addr` 0x667e: own SN -> address set unless 0/FF, ACK always,
    // contact; never NACK.
    if (!own_serial(p))
    {
      return;
    }
    if (p[4] != kReplyAddress && p[4] != kBroadcast)
    {
      set_address(p[4]);
    }
    send_ack(out);
    contact(now_ms, out);
    return;
  case kCodeCheckSerial:
    // `tfb_req03_check_serial` 0xda48: bytes 0..3 = own SN -> serial reply (bytes 4..7 ignored).
    if (own_serial(p))
    {
      build_serial(serial_, reply);
      send(reply, out);
    }
    return;
  case kCodeStatus:
    // `tfb_req04_status` 0xd6b8: contact, then the status reply.
    if (!contact(now_ms, out))
    {
      status(false, out, now_ms, false);
    }
    return;
  case kCodeSeek:
    seek(now_ms, out);
    return;
  case kCodeNop06:
    // `tfb_req06_nop` 0xd6c4: no action, no reply.
    return;
  default:
    break;
  }
  if (!common_request(frame.code(), out))
  {
    // 0x11, 0x12, 0x16, 0x17, 0x18, 0x30, 0x31: the panel model.
    model_request(frame, now_ms, out);
  }
}

}  // namespace tfbus::link
