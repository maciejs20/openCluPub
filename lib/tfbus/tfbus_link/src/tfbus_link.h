#pragma once

// TF-Bus link rules of one imitated module (docs/tfbus-spec.md §3): the framer of the flavor, the own address,
// SETLOCADDR, RESET, SEEK and its delayed reply, FORCEASK, PING, the serial and version requests, record frames,
// CLU contact and the IO8 address loss; type-specific requests go to the Module model.
//
// Per flavor (module code cited in tfbus_link_io8.cpp, tfbus_link_dfm.cpp, tfbus_link_sp.cpp):
// - frames are handled for the own address or broadcast (IO8 `TfBus__dispatch` 0x3758, DFM `tfb_rx_parse` 0x40e4,
//   SmartPanel in the framer);
// - the own address is 0xFF after construction and reset (RAM only);
// - RESET 0x07 sends nothing and sets Outcome::reset_request; the owner restarts and calls reset();
// - the SEEK reply is sent by poll() when its timer expires, without a new address check (IO8 `tfb_poll` 0x2458,
//   DFM `proto_seek_reply` 0x4734, SP `tfb_poll` 0x6622 all send unconditionally);
// - every CLU contact goes to Module::on_contact(); when the model restarts (SP `link_set_state` 0x8990 on the
//   CLU's return after NO CLU) the link sends nothing more for that frame and sets Outcome::reset_request;
// - the SmartPanel framer reports every byte from the 4th of an own/broadcast frame to Module::on_rx_activity()
//   before the frame is handled (SP `tfb_rx_byte` 0x64d8 -> `prox_invalidate` 0xa21c);
// - a frame completed while further received bytes already wait is dropped unapplied and unanswered (deviation A-119
//   extension, operator 2026-10-25, Z-837): the original module is never that late, its reply would land in the
//   next window.
//
// Not thread-safe: one owner (the TF-Bus task) calls every method; the Module and ReplySink are called from it.

#include <cstdint>

#include "tfbus_framer.h"
#include "tfbus_identity.h"
#include "tfbus_module.h"
#include "tfbus_seek.h"

namespace tfbus::link
{

// IO8: the address is forgotten when more than this has passed since the last dispatched frame (IO8 `tfb_poll`
// 0x2458 with `sys_tick_elapsed` 0x274c: now - last > 10000 ms).
constexpr uint32_t kIo8AddressLossMs = 10000;
// ms_since_contact() before the first contact.
constexpr uint32_t kNoContact = UINT32_MAX;

// What one received frame caused.
struct Outcome
{
  uint8_t replies = 0;          // frames sent to the sink
  bool reset_request = false;   // RESET 0x07 or a model restart on contact: the owner restarts the module
  bool seek_scheduled = false;  // SEEK while unaddressed: the reply timer runs
  bool dispatched = false;      // own or broadcast frame with a handler (IO8 address-loss time taken)
  bool frame = false;           // a complete frame came out of the framer
  bool stale = false;           // the frame was complete while more bytes were already received: dropped (Z-837)
};

// Link of one module: serial number, identity (with the flavor), model and reply sink.
class Link
{
public:
  // Unaddressed link, no contact yet, timers started at now_ms; now_ms is the module's tick 0 (its start).
  Link(uint32_t serial, const Identity &identity, Module &module, ReplySink &sink, uint32_t now_ms = 0) noexcept;

  // Feeds one received byte; a completed frame is handled at once.
  Outcome on_byte(uint8_t byte, uint32_t now_ms) noexcept { return on_byte(byte, now_ms, false); }

  // Feeds one received byte; `more_pending` tells that further received bytes already wait behind it.  A frame
  // completed by this byte while more bytes wait is stale (spec R-L3, R-L4, Z-837): the CLU has moved on, so the
  // frame is kept as last_frame() but neither applied nor answered (no model call, no reply, no contact) and
  // Outcome::frame and Outcome::stale are set.  Without waiting bytes the frame is handled at once.
  Outcome on_byte(uint8_t byte, uint32_t now_ms, bool more_pending) noexcept;

  // Handles one complete frame from the framer of this flavor.
  Outcome on_frame(const Frame &frame, uint32_t now_ms) noexcept;

  // Main-loop step: the IO8 address loss, the SmartPanel receive reset and the due SEEK reply.  Returns true when
  // the SEEK reply was sent.
  bool poll(uint32_t now_ms) noexcept;

  // Milliseconds from now_ms until poll() has something to do: the SEEK reply due, the IO8 address loss or the
  // SmartPanel receive reset, whichever comes first (0: due now).  The owner waits at most this long for bytes.
  uint32_t ms_to_next_poll(uint32_t now_ms) const noexcept;

  // State after a module restart whose first tick is at now_ms: address 0xFF, buffer empty, SEEK timer stopped and
  // its index 0, contact and address-loss times restarted, the module tick counted from now_ms.
  void reset(uint32_t now_ms) noexcept;

  // Own address (0xFF when none).
  uint8_t address() const noexcept { return address_; }

  // Milliseconds since the last CLU contact, kNoContact before the first one.
  uint32_t ms_since_contact(uint32_t now_ms) const noexcept;

  // The last complete frame out of the framer (also while it is being handled, so a reply sink can see its
  // address); empty before the first one.  reset() keeps it.
  const Frame &last_frame() const noexcept { return last_frame_; }

  // Frames the framer dropped for a wrong XOR since construction (statistics; reset() keeps the count).
  uint32_t xor_errors() const noexcept { return framer_.xor_errors(); }

private:
  // Per-flavor request handling (tfbus_link_<flavor>.cpp).
  void io8_frame(const Frame &frame, uint32_t now_ms, Outcome &out) noexcept;
  void dfm_frame(const Frame &frame, uint32_t now_ms, Outcome &out) noexcept;
  void sp_frame(const Frame &frame, uint32_t now_ms, Outcome &out) noexcept;
  void io8_request(const Frame &frame, uint32_t now_ms, Outcome &out) noexcept;
  void dfm_request(const Frame &frame, uint32_t now_ms, Outcome &out) noexcept;

  // Common steps (tfbus_link.cpp).
  bool common_request(uint8_t code, Outcome &out) noexcept;
  void records(const Frame &frame, Outcome &out) noexcept;
  void seek(uint32_t now_ms, Outcome &out) noexcept;
  void status(bool force, Outcome &out, uint32_t now_ms, bool contact_on_reply) noexcept;
  void model_request(const Frame &frame, uint32_t now_ms, Outcome &out) noexcept;
  bool own_serial(const uint8_t *bytes) const noexcept;
  bool own_or_broadcast(const Frame &frame) const noexcept;
  void set_address(uint8_t address) noexcept;
  void send(const Frame &frame, Outcome &out) noexcept;
  void send_ack(Outcome &out) noexcept;
  void send_nack(Outcome &out) noexcept;
  bool contact(uint32_t now_ms, Outcome &out) noexcept;

  uint32_t serial_;
  Identity identity_;
  Module &module_;
  ReplySink &sink_;
  Framer framer_;
  SeekTimer seek_;
  Frame last_frame_{};
  uint8_t address_ = kUnassigned;
  bool has_contact_ = false;
  uint32_t contact_ms_ = 0;
  uint32_t dispatch_ms_ = 0;  // IO8 `g_tfb_last_rx`
  uint32_t tick0_ms_ = 0;     // the module's tick 0: the SEEK slot uses the tick (`sys_millis`), not the owner's time
};

}  // namespace tfbus::link
