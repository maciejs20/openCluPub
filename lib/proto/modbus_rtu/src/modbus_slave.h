#pragma once

// Slave side of Modbus RTU (Modbus Application Protocol V1.1b3, Modbus over Serial Line V1.02) for the GATE
// ModbusSlaveRTU objects (docs/gate-modbus/modbus.md 8): the register map of the objects, the request parse of
// function codes 1, 2, 3, 4, 5, 6, 15 and 16, the normal and exception responses, the queue of the entries a master
// wrote, and the receiver that cuts the byte stream into request frames (t3.5 silence or a complete request) and
// drops the echo of the own response.  Pure logic, no hardware.
//
// Threads: no shared state; the owner (src/plugins/rs485/) keeps one SlaveMap under its lock and one SlaveReceiver
// in the cluio task.
//
// Points the sources leave open (Z-538) follow the conservative choices named at each function: units answered are
// the DeviceAddress values of the entries (1-247; 0 is the broadcast), an address no entry of the addressed unit
// covers is exception 2, a write that covers only part of a multi-register entry is exception 2, the first entry in
// map order wins when two cover the same address.

#include <cstddef>
#include <cstdint>

#include "modbus_codec.h"
#include "modbus_frame.h"

namespace modbus_rtu
{

// One map entry: one ModbusSlaveRTU object.  Coils and discrete inputs are one bit (regs[0] 0 or 1, count 1);
// registers are `count` (1-4) registers in wire order (the codec's endianness already applied).
struct SlaveRegister
{
  uint8_t unit = 0;
  RegisterType type = RegisterType::HoldingRegisters;
  uint16_t address = 0;
  uint8_t count = 1;
  uint16_t regs[4] = {};
  bool queued = false; // written by a master and waiting in the write queue
};

// Result of serving one request frame.
enum class ServeResult : uint8_t
{
  Reply = 0,  // `out` holds the response (normal or exception)
  Silent,     // a broadcast (or the map busy): no response
  Crc,        // the CRC does not match: no response (Modbus over Serial Line 2.5.1.2)
  Malformed,  // too short or a length that does not fit the function: no response
  Foreign,    // a valid frame for a unit this map does not answer: no response, not counted
};

// Register map of the slave objects with the queue of entries a master wrote.  The entries and the queue are the
// caller's storage (`cap` each); every entry is at most once in the queue (`queued`), so the queue never overflows.
class SlaveMap
{
public:
  // Uses `entries` (`count` filled) and `queue` (`count` slots).
  void init(SlaveRegister *entries, uint16_t *queue, uint16_t count);

  // Serves request frame `frame` (`len` bytes with CRC): reads copy the entries' registers, writes replace them and
  // queue the entries whose registers changed.  `out_len` is the response length on Reply.  `exception` is the code
  // of an exception reply (0 for a normal one).
  ServeResult serve(const uint8_t *frame, std::size_t len, uint8_t *out, std::size_t cap, std::size_t &out_len,
                    uint8_t &exception);

  // Sets the registers of entry `index` (Lua SetValue); false for an index out of range.  Not queued.
  bool set(uint16_t index, const uint16_t *regs);

  // Takes the oldest written entry: its index and registers; false when the queue is empty.
  bool take(uint16_t &index, uint16_t *regs);

  uint16_t count() const
  {
    return count_;
  }

private:
  SlaveRegister *find(uint8_t unit, RegisterType type, uint16_t address, uint8_t &offset);
  bool unit_known(uint8_t unit) const;
  uint8_t read(uint8_t unit, RegisterType type, uint16_t address, uint16_t qty, uint8_t *data);
  uint8_t write(uint8_t unit, RegisterType type, uint16_t address, uint16_t qty, const uint8_t *data, bool bits,
                bool dry);
  void push(SlaveRegister &e);
  // Serves a read request FC 1-4 (serve); returns its exception code, 0 with `data` / `data_len` filled.
  uint8_t serve_read(uint8_t unit, uint8_t fc, const uint8_t *frame, uint8_t *data, std::size_t &data_len);
  // Serves a write request FC 5 / 6 / 15 / 16 (serve); returns its exception code, 0 when applied.
  uint8_t serve_write(uint8_t unit, uint8_t fc, const uint8_t *frame);

  SlaveRegister *entries_ = nullptr;
  uint16_t *queue_ = nullptr;
  uint16_t count_ = 0;
  uint16_t head_ = 0;
  uint16_t size_ = 0;
};

// Length of the complete request whose first `len` bytes are `buf`: 8 for FC 1-6, 9 + byte count for FC 15 / 16;
// 0 while not yet known (fewer than 7 bytes of FC 15 / 16) and for another function code (the t3.5 silence ends it).
std::size_t expected_request_length(const uint8_t *buf, std::size_t len);

// Bytes of one request frame as they arrive.  A frame ends when the bytes form a complete request
// (expected_request_length) whose CRC checks, or when the line was silent for t3.5 after the last byte (another
// slave's reply on a shared line); a buffer that overflows
// kMaxAdu is dropped up to the next silence.  The echo of the own response (a transceiver without a DE line hears
// itself) is dropped byte by byte while it matches.
class SlaveReceiver
{
public:
  // Clears the frame and the echo.
  void reset();

  // Adds `n` bytes received at `now_us`.
  void push(const uint8_t *data, std::size_t n, uint32_t now_us);

  // True when a frame is complete at `now_us` for format `s`: its bytes are frame() / length(); call consume() after
  // serving it.  The length of a request ends the frame at once only when its CRC checks; otherwise the frame ends
  // at t3.5 of silence.  A silent-ended buffer whose CRC fails but whose tail is a whole request with a good CRC (the
  // master's request glued to a foreign reply in one read) is cut to that tail.  A partly matched echo followed by
  // silence was a request after all: its bytes are restored.  An overflowed buffer is dropped at the silence
  // (false).
  bool ready(uint32_t now_us, const SerialParams &s);

  // Drops the current frame; bytes received after it stay for the next one.
  void consume();

  // The response `frame` (`n` bytes) may come back: those bytes are dropped first.
  void expect_echo(const uint8_t *frame, std::size_t n);

  const uint8_t *frame() const
  {
    return buf_;
  }
  std::size_t length() const
  {
    return frame_len_;
  }

private:
  void append(uint8_t byte);
  void restore_echo();

  uint8_t buf_[kMaxAdu] = {};
  std::size_t len_ = 0;
  std::size_t frame_len_ = 0;
  bool overflow_ = false;
  uint32_t last_us_ = 0;
  uint8_t echo_[kMaxAdu] = {};
  std::size_t echo_len_ = 0;
  std::size_t echo_pos_ = 0;
};

} // namespace modbus_rtu
