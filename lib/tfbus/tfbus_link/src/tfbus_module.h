#pragma once

// Interfaces between the TF-Bus link (tfbus_link.h) and its surroundings (docs/tfbus-spec.md §3, §4):
// - Module: what a module type model implements (stages 1d, 2a, 3a): the STATUS reply, records, the type-only
//   requests, FORCEASK, DL events, the DFM 1-Wire hub flag, the SmartPanel receive activity and the CLU contact;
// - ReplySink: where the link puts the reply frames (the UART transmit path of src/tfbus, a list in tests).
//
// The link calls both from its own thread only (the TF-Bus task); implementations need no locking against the link.

#include <cstdint>

#include "tfbus_frame.h"
#include "tfbus_records.h"

namespace tfbus::link
{

// What the model did with one record of a record frame (IO8 `HwObjTable__dispatch` 0x4648, DFM
// `map_obj_dispatch` 0x2c5a: one handler call, and its own reply, per known record).
enum class RecordResult : uint8_t
{
  Unknown,  // no handler for the record type: skipped silently
  Ack,      // handled, ACK sent for this record
  Nack,     // refused, NACK sent for this record
  Handled   // handled without a reply
};

// Module type model seen by the link.
class Module
{
public:
  // STATUS 0x04 (force false) or FORCE_GET_STATUS 0x0B (force true).  Returns true with the reply in `reply`.
  virtual bool on_status(bool force, Frame &reply) noexcept = 0;

  // One record of a record frame; the link sends ACK or NACK as returned.
  virtual RecordResult on_record(const Record &record) noexcept = 0;

  // A type-only request (SmartPanel 0x11, 0x12, 0x16, 0x17, 0x18, 0x30, 0x31; DFM 0x0A) received at now_ms (the
  // SmartPanel handlers start module timers).  Returns true with the reply in `reply`, false for no reply.
  virtual bool on_request(uint8_t code, const uint8_t *payload, uint8_t len, uint32_t now_ms,
                          Frame &reply) noexcept = 0;

  // FORCEASK 0x2A on the DFM: mark every value changed (DFM `proto_h_forceask` 0x2e0e); the link sends the ACK.
  virtual void on_forceask() noexcept = 0;

  // Module broadcast 0xF1 on the IO8 (`proto_req_dl_event` 0x22FA); the model applies it only in DL mode.
  virtual void on_dl_event(uint16_t group, uint8_t event) noexcept = 0;

  // DFM: true when the module is a 1-Wire hub, so SETLOCADDR is answered with the hub record instead of ACK
  // (DFM `proto_h_setlocaddr` 0x455c).
  virtual bool hub() const noexcept = 0;

  // SmartPanel only: one received byte from the 4th on of a frame whose byte 0 is AA and byte 1 the own address or
  // FF, before its code lookup and XOR check (SP `tfb_rx_byte` 0x64d8 calls `prox_invalidate` 0xa21c there: the
  // current proximity sample is invalid).  The IO8 and DFM flavors never call it.
  virtual void on_rx_activity() noexcept = 0;

  // CLU contact at now_ms, for every flavor where the link takes contact (SP `link_on_clu_frame` 0x89e4).  Returns
  // true when the module restarts now (SP `link_set_state` 0x8990: the change back to "CLU present" is a software
  // reset inside the request handler): the link then sends nothing more for this frame, sets
  // Outcome::reset_request and leaves its own state; the owner resets link and model as for RESET 0x07.
  virtual bool on_contact(uint32_t now_ms) noexcept = 0;

protected:
  ~Module() = default;
};

// Receiver of the frames the link transmits.
class ReplySink
{
public:
  // Transmits one complete frame.
  virtual void send(const Frame &frame) noexcept = 0;

protected:
  ~ReplySink() = default;
};

}  // namespace tfbus::link
