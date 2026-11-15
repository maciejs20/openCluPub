#pragma once

// TF-Bus link facts shared by the framers, the builders and the link rules of lib/tfbus/tfbus_link
// (docs/tfbus-spec.md §2, §3): frame bytes, request codes, buffer sizes and the request tables of the three module
// flavors the panel imitates, each with the payload length the original module reads for the code.
//
// Sources (docs/module-firmware/, docs/smartpanel-firmware/ analyses; function names and addresses as in the module
// code): IO_MODULE_DIN_8 2.0.2 (IO8) `ReqTable__payload_len` 0x452E, `g_known_req_len` (TF2 §2.1),
// `HwObjTable__knows` 0x463A; DIGITAL_IN_FM 1.1.4 (DFM) `map_cmd_payload_len` 0x2b58, `k_tfb_known_codes` 0x5a48;
// SMART_PANEL_FM_4 7.0.6 (SP) `tfb_rx_byte` 0x64d8.
//
// Constants only, no state: any thread.

#include <array>
#include <cstddef>
#include <cstdint>

namespace tfbus::link
{

// The module whose link behaviour is imitated; the framer, the request set and the link rules differ per flavor.
enum class Flavor : uint8_t
{
  Io8,        // IO_MODULE_DIN_8 2.0.2 (code base A)
  Dfm,        // DIGITAL_INPUT_MINI_FM, behaviour of DIGITAL_IN_FM 1.1.4 (code base C)
  SmartPanel  // SMART_PANEL_FM_4 7.0.6
};

// First byte of every frame (TF2 §2.1).
constexpr uint8_t kSync = 0xAA;
// Address byte of a slave reply (TF2 §2.2).
constexpr uint8_t kReplyAddress = 0x00;
// Broadcast address; also the own address of a module without an assigned one (TF2 §3).
constexpr uint8_t kBroadcast = 0xFF;
// Own address after reset: not assigned (TF2 §3, RAM only).
constexpr uint8_t kUnassigned = 0xFF;

// Receive buffer of every module flavor: 30 bytes (IO8 `FrameParser__create` 0x442c buf[30], DFM `tfb_rx_parse`
// reads at most 0x1e bytes, SP `tfb_rx_byte` appends while < 0x1e).
constexpr uint8_t kRxBufferSize = 30;
// A master frame is accepted only while payload length + 4 < 31 (IO8 0x4350, DFM 0x40e4).
constexpr uint8_t kMaxFrameLimit = 31;
// Bytes around the payload of a master frame: AA, address, code, XOR.
constexpr uint8_t kFrameOverhead = 4;
// Size of every frame buffer of the library (32 B: the longest reply the CLU reads, TF2 §2.2).
constexpr std::size_t kFrameCapacity = 32;
// A module reply is kept only while its whole frame stays below 31 B (DFM `txbuf_add_record` 0x4370 and
// `txbuf_add_raw` 0x4600: total < 0x1f).
constexpr uint8_t kReplyLimit = 31;

// Request codes (TF2 §2.1, SPP §2.1, DISC §2.1).
constexpr uint8_t kCodePing = 0x01;
constexpr uint8_t kCodeSetLocAddr = 0x02;
constexpr uint8_t kCodeCheckSerial = 0x03;
constexpr uint8_t kCodeStatus = 0x04;
constexpr uint8_t kCodeGetSerial = 0x05;
constexpr uint8_t kCodeNop06 = 0x06;
constexpr uint8_t kCodeReset = 0x07;
constexpr uint8_t kCodeSeek = 0x08;
constexpr uint8_t kCodeOneWireDisc = 0x0A;
constexpr uint8_t kCodeForceGetStatus = 0x0B;
constexpr uint8_t kCodeRecordsAlt = 0x10;  // DFM accepts the record frame with this code too (DFM 0x40e4)
constexpr uint8_t kCodeVoltageType = 0x19;
constexpr uint8_t kCodeForceAsk = 0x2A;
constexpr uint8_t kCodeRecords = 0xF0;
constexpr uint8_t kCodeDlEvent = 0xF1;
constexpr uint8_t kCodeGetVersion = 0xF9;
constexpr uint8_t kCodeBoot = 0xFD;

// Slave reply length bytes that mean NACK and ACK (TF2 §2.2).
constexpr uint8_t kLenNack = 0x00;
constexpr uint8_t kLenAck = 0x01;

// A request code with the payload length the module reads after it.
struct CodeLen
{
  uint8_t code;
  uint8_t len;
};

// IO8 handler table (`ReqTable__payload_len` 0x452E): codes with a handler; this length wins over the known list.
inline constexpr std::array<CodeLen, 13> kIo8Handlers{{{0x01, 0},
                                                       {0x02, 5},
                                                       {0x03, 0},
                                                       {0x04, 0},
                                                       {0x05, 0},
                                                       {0x07, 0},
                                                       {0x08, 0},
                                                       {0x0B, 0},
                                                       {0x19, 0},
                                                       {0x2A, 0},
                                                       {0xF1, 3},
                                                       {0xF9, 0},
                                                       {0xFD, 3}}};

// The 22 codes every code base A/C module frames (TF2 §2.1 `g_known_req_len`, DFM `k_tfb_known_codes` 0x5a48).
inline constexpr std::array<CodeLen, 22> kKnownList{{{0x07, 0}, {0x02, 5}, {0x08, 0}, {0x2A, 0}, {0x04, 0}, {0xF9, 0},
                                                     {0xFA, 0}, {0xFB, 21}, {0xFC, 0}, {0xFE, 3}, {0xFD, 3}, {0x30, 22},
                                                     {0x31, 22}, {0x01, 0}, {0x05, 0}, {0x06, 0}, {0x0A, 0}, {0x26, 3},
                                                     {0x27, 3}, {0x16, 4}, {0x0B, 0}, {0xF1, 3}}};

// The 16 codes the SmartPanel frames (SP `tfb_rx_byte` 0x64d8 code chain).
inline constexpr std::array<CodeLen, 16> kSmartPanelCodes{{{0x01, 0},
                                                           {0x02, 5},
                                                           {0x03, 8},
                                                           {0x04, 0},
                                                           {0x05, 0},
                                                           {0x06, 0},
                                                           {0x07, 0},
                                                           {0x08, 0},
                                                           {0x11, 1},
                                                           {0x12, 1},
                                                           {0x16, 4},
                                                           {0x17, 3},
                                                           {0x18, 3},
                                                           {0x30, 22},
                                                           {0x31, 22},
                                                           {0xF9, 0}}};

// Returns the payload length of `code` in `table`, or -1 when the table does not hold the code.
template <std::size_t N> constexpr int table_len(const std::array<CodeLen, N> &table, uint8_t code) noexcept
{
  for (const CodeLen &entry : table)
  {
    if (entry.code == code)
    {
      return entry.len;
    }
  }
  return -1;
}

}  // namespace tfbus::link
