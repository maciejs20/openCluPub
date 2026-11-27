#pragma once

// When the RMT channels of a 1-Wire bus are enabled (Z-233).  Every non-DMA RMT channel of ESP-IDF holds a
// CPU_FREQ_MAX power-management lock while it is enabled (esp_driver_rmt rmt_common.c, rmt_tx.c/rmt_rx.c
// enable/disable), so a bus whose channels stay enabled keeps the CPU at its highest clock.  The bus therefore
// enables its channels only for the duration of an operation: the first operation that opens enables them, the
// last one that closes disables them.  Operations nest (a plugin step such as "read one sensor" holds the bus
// over its reset, writes and reads, and each of those holds it too), so one count decides.
//
// The caller drives the hardware: enter() says when to enable, enabled() records whether that worked, leave() says
// when to disable, stop() says whether the channels must be disabled before they are deleted.  A failed enable
// leaves the channels disabled; the operations see active() false and fail, and nothing is disabled at the end.
//
// Thread contract: no module state; one object per bus, used by the one task that drives the bus (cluio).

#include <cstdint>

namespace onewire_model
{

class ChannelHold
{
public:
  // Opens one operation.  true = it is the outermost one: the caller enables the channels now and reports the
  // result with enabled().  Nested opens return false and change nothing on the hardware.
  bool enter()
  {
    return depth_++ == 0;
  }

  // Records whether enabling the channels (after enter() returned true) succeeded.
  void enabled(bool ok)
  {
    on_ = ok;
  }

  // True while the channels are enabled: operations may use the bus.
  bool active() const
  {
    return on_;
  }

  // Closes one operation.  true = the outermost one closed while the channels are enabled: the caller disables
  // them now (the hold already counts them as disabled).  A close without an open is ignored and returns false.
  bool leave()
  {
    if (depth_ == 0)
    {
      return false;
    }
    --depth_;
    if (depth_ != 0 || !on_)
    {
      return false;
    }
    on_ = false;
    return true;
  }

  // The bus stops.  true = the channels are enabled and the caller disables them before deleting them; the hold is
  // back to its initial state either way (closes of operations still open are then ignored).
  bool stop()
  {
    const bool was_on = on_;
    on_ = false;
    depth_ = 0;
    return was_on;
  }

  // Operations open now (0 when the bus is idle).
  uint16_t depth() const
  {
    return depth_;
  }

private:
  uint16_t depth_ = 0; // open operations; nesting is shallow (plugin step, bus operation, write_byte)
  bool on_ = false;    // channels enabled
};

} // namespace onewire_model
