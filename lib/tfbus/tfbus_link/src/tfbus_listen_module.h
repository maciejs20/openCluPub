#pragma once

// Listen-only type model of the TF-Bus link (docs/tfbus-spec.md §9 stage 1c; operator 2026-10-24: until a type model
// exists, stage 1d, the tfbus image only listens and never transmits): a Module that answers nothing – no STATUS
// reply, every record unknown, no type-only reply, no FORCEASK or DL effect, no 1-Wire hub, no receive-activity
// effect and never a restart on contact.  With it the link still
// frames and decodes the bus (counters, last frame, CLU contact), and the transmit guard refuses every frame the
// link's own rules would send.
//
// Stateless: any thread; the link calls it from its owner task.

#include "tfbus_module.h"

namespace tfbus::link
{

// Module that answers nothing.
class ListenModule final : public Module
{
public:
  // No STATUS reply.
  bool on_status(bool, Frame &) noexcept override { return false; }
  // No record has a handler.
  RecordResult on_record(const Record &) noexcept override { return RecordResult::Unknown; }
  // No type-only reply.
  bool on_request(uint8_t, const uint8_t *, uint8_t, uint32_t, Frame &) noexcept override { return false; }
  // FORCEASK changes nothing.
  void on_forceask() noexcept override {}
  // DL events are not applied.
  void on_dl_event(uint16_t, uint8_t) noexcept override {}
  // Not a 1-Wire hub.
  bool hub() const noexcept override { return false; }
  // Receive activity changes nothing.
  void on_rx_activity() noexcept override {}
  // A contact never restarts the module.
  bool on_contact(uint32_t) noexcept override { return false; }
};

}  // namespace tfbus::link
