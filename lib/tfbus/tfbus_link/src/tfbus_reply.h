#pragma once

// Reply and broadcast builders of the TF-Bus link (docs/tfbus-spec.md §2, §3): ACK, NACK, a data reply, a record
// reply, the SEEK reply, the serial and version replies, the DFM hub record and the DL broadcast.  Every builder
// writes a whole frame with its XOR into a caller's Frame.
//
// Size rule of every module reply (DFM `txbuf_add_raw` 0x4600, `txbuf_add_record` 0x4370): a part is added only
// while the whole frame stays below 31 B; a record that does not fit is left out (RecordReply::add returns false).
//
// CLU record rules (spec §3.4, Z-840, Z-850), enforced by RecordReply::add: 0x0B with byte_nr 3 and 0x0D with
// byte_nr 2 only (any other value halts the CLU), 0x01 with byte_nr at most 1 and 0x02 with bit_nr at least 8 (else
// the CLU ignores them; a 0x02 bit_nr that is not a multiple of 8 is only logged by the CLU and still used).  The
// MINI model (stage 3) must build its records with these builders, answer SETLOCADDR always with the hub record
// and on FORCEASK mark every DIN changed and every sensor state 3 (spec §4.3.2).
//
// Pure functions and a value class: any thread, one owner per object.

#include <cstdint>

#include "tfbus_frame.h"
#include "tfbus_identity.h"

namespace tfbus::link
{

// Writes ACK `AA 00 01 AB`.
void build_ack(Frame &out) noexcept;

// Writes NACK `AA 00 00 AA`.
void build_nack(Frame &out) noexcept;

// Writes the data reply `AA 00 L data… XOR` (L = n + 1).  Returns false and leaves out.len 0 when the frame would
// reach 31 B.
bool build_data(const uint8_t *data, uint8_t n, Frame &out) noexcept;

// Writes the SEEK reply `AA 00 08 SN0..SN3 hwType fwType fwApiVer XOR` (IO8 `tfb_poll` 0x2458, DFM
// `proto_seek_reply` 0x4734, SP `tfb_send_seek_reply` 0x68d4); SN little endian.
void build_seek_reply(uint32_t serial, const Identity &id, Frame &out) noexcept;

// Writes the serial reply `AA 00 05 SN0..SN3 XOR` (request 0x05).
void build_serial(uint32_t serial, Frame &out) noexcept;

// Writes the GET_VER reply: `AA 00 04 v0 v1 v2 XOR`, or `AA 00 05 v0 v1 v2 hwVer XOR` with a hardware version.
void build_version(const Identity &id, Frame &out) noexcept;

// Writes the DFM 1-Wire hub record reply to SETLOCADDR `AA 00 0A 01 0C 05 00 SN0..SN3 01 XOR`
// (DFM `proto_h_setlocaddr` 0x455c).
void build_hub_record(uint32_t serial, Frame &out) noexcept;

// Writes the module DL broadcast `AA FF F1 g_lo g_hi ev XOR` (TF2 §6).
void build_dl_broadcast(uint16_t group, uint8_t event, Frame &out) noexcept;

// Record reply `AA 00 L cnt {type byte_nr bit_nr data[byte_nr]}… XOR`, filled record by record.
class RecordReply
{
public:
  // Starts an empty reply (count 0).
  RecordReply() noexcept;

  // Appends one record when the CLU accepts its type, byte_nr and bit_nr (rules above) and the frame stays below
  // 31 B; else adds nothing (count and frame unchanged).  Returns true when it was added.
  bool add(uint8_t type, uint8_t byte_nr, uint8_t bit_nr, const uint8_t *data) noexcept;

  // Number of records added.
  uint8_t count() const noexcept { return frame_.bytes[3]; }

  // Writes L and the XOR and returns the finished frame; the reply can be extended and finished again.
  const Frame &finish() noexcept;

private:
  Frame frame_;
  uint8_t end_;  // index of the XOR byte (records end before it)
};

}  // namespace tfbus::link
