#pragma once

// Per-flavor receive step of the TF-Bus framer (internal to lib/tfbus/tfbus_link, used by tfbus_framer.cpp): one
// function per imitated module, each called after a byte was appended, each a faithful copy of the module's parser
// decisions (cited in its .cpp).
//
// Pure functions on a caller's buffer: the thread that feeds the framer.

#include <cstdint>

#include "tfbus_frame.h"
#include "tfbus_rx_buffer.h"

namespace tfbus::link::detail
{

// IO8 parser step (tfbus_framer_io8.cpp).  Returns true and fills out when a frame is complete.
bool io8_step(RxBuffer &rx, Frame &out) noexcept;

// DFM parser step (tfbus_framer_dfm.cpp).  Returns true and fills out when a frame is complete.
bool dfm_step(RxBuffer &rx, Frame &out) noexcept;

// SmartPanel parser step with its address filter (tfbus_framer_sp.cpp).  Returns true and fills out when a frame
// to own_address or broadcast is complete.  `rx_activity` is set when the step reached the point where SP
// `tfb_rx_byte` 0x64d8 calls `prox_invalidate` 0xa21c (byte 0 AA, byte 1 own or FF, at least 4 bytes held).
bool sp_step(RxBuffer &rx, uint8_t own_address, Frame &out, bool &rx_activity) noexcept;

// Payload length of a code for the IO8 parser, or -1 when it is unknown (tfbus_framer_io8.cpp).
int io8_payload_len(const uint8_t *frame) noexcept;

// Payload length of a code for the DFM parser, or -1 when it is unknown (tfbus_framer_dfm.cpp).
int dfm_payload_len(const uint8_t *frame) noexcept;

}  // namespace tfbus::link::detail
