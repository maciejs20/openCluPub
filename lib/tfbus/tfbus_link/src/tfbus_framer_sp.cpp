// SmartPanel receive step of the TF-Bus framer (tfbus_framer_steps.h): the decisions of SMART_PANEL_FM_4 7.0.6
// `tfb_rx_byte` 0x64d8 with `tfb_rx_shift` 0x6478 and `tfb_rx_dispatch` 0x649a.  The address filter sits in the
// framer: only frames to the own address or to broadcast are handed over.  The 1000 ms reset of `tfb_poll` 0x6622
// is in tfbus_framer.cpp.
#include "tfbus_framer_steps.h"

#include "tfbus_xor.h"

namespace tfbus::link::detail
{

// One SmartPanel parser pass after an appended byte; any thread that owns rx.
bool sp_step(RxBuffer &rx, uint8_t own_address, Frame &out, bool &rx_activity) noexcept
{
  rx_activity = false;
  // Byte 0 not AA: drop one byte at a time until byte 0 is AA or the buffer is empty.
  if (rx.buf[0] != kSync)
  {
    while (rx.count != 0)
    {
      rx.drop(1);
      if (rx.buf[0] == kSync)
      {
        return false;
      }
    }
    return false;
  }
  if (rx.count < 2)
  {
    return false;
  }
  const uint8_t addr = rx.buf[1];
  if (addr != own_address && addr != kBroadcast)
  {
    rx.drop(1);
    return false;
  }
  if (rx.count < kFrameOverhead)
  {
    return false;
  }
  // `tfb_rx_byte`: `prox_invalidate` on every byte from the 4th on, before the code lookup and the XOR check, so
  // also for an unknown code and a bad XOR.
  rx_activity = true;
  const int n = table_len(kSmartPanelCodes, rx.buf[2]);
  if (n < 0)
  {
    rx.drop(1);
    return false;
  }
  // `tfb_rx_dispatch`: act once count > n + 3; the XOR is byte n + 3.
  if (rx.count <= n + 3)
  {
    return false;
  }
  const uint8_t len = static_cast<uint8_t>(n + kFrameOverhead);
  if (!xor_ok(rx.buf.data(), len))
  {
    ++rx.xor_errors;
    rx.drop(1);
    return false;
  }
  rx.take(len, out);
  rx.count = 0;
  return true;
}

}  // namespace tfbus::link::detail
