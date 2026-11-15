#pragma once

// Byte-at-a-time TF-Bus framer of lib/tfbus/tfbus_link (docs/tfbus-spec.md §2): one receive buffer and the parser
// rules of the imitated module flavor (IO8, DFM, SmartPanel; tfbus_framer_*.cpp).  `push()` hands over at most one
// complete master frame per byte.  No flavor ends a frame on a pause between bytes: only the length and the XOR
// count (capture Z-808: pauses of 9.1 and 4.1 ms inside one STATUS frame).  The SmartPanel flavor filters the
// address in the framer and resets its buffer after 1000 ms without a valid frame (`poll()`).
//
// Not thread-safe: one owner (the TF-Bus receive path) calls every method.

#include <cstdint>

#include "tfbus_codes.h"
#include "tfbus_frame.h"
#include "tfbus_rx_buffer.h"

namespace tfbus::link
{

// SmartPanel: the receive buffer is reset when this long has passed without a valid frame (SP `tfb_poll` 0x6622,
// `sys_elapsed` 0x61ba: now - last > 1000 ms).
constexpr uint32_t kSmartPanelRxResetMs = 1000;

// Framer of one module flavor.
class Framer
{
public:
  // Starts empty, with no own address (0xFF).
  explicit Framer(Flavor flavor) noexcept;

  // Own address for the SmartPanel address filter (the other flavors filter in the link).
  void set_own_address(uint8_t address) noexcept { own_address_ = address; }

  // Feeds one byte received at now_ms.  Returns true and fills out when it completes a frame.
  bool push(uint8_t byte, uint32_t now_ms, Frame &out) noexcept;

  // Main-loop step: the SmartPanel 1000 ms buffer reset; nothing for the other flavors.
  void poll(uint32_t now_ms) noexcept;

  // Milliseconds from now_ms until poll() resets the SmartPanel buffer (0: due now); UINT32_MAX for the other
  // flavors, which have no such reset.
  uint32_t ms_until_reset(uint32_t now_ms) const noexcept;

  // Empties the buffer (address loss, reset).
  void reset() noexcept { rx_.clear(); }

  // True when the last push() reached the SmartPanel receive-activity point (tfbus_framer_steps.h sp_step); always
  // false for the other flavors, which have no such call.
  bool rx_activity() const noexcept { return rx_activity_; }

  // Bytes held now.
  uint8_t count() const noexcept { return rx_.count; }

  // Frames dropped for a wrong XOR since construction (reset() keeps the count).
  uint32_t xor_errors() const noexcept { return rx_.xor_errors; }

private:
  RxBuffer rx_;
  Flavor flavor_;
  uint8_t own_address_ = kUnassigned;
  bool rx_activity_ = false;    // SP: the last push() reached the `prox_invalidate` point
  uint32_t last_valid_ms_ = 0;  // SP: time of the last valid frame or reset (`tfb_init` starts it at 0)
};

}  // namespace tfbus::link
