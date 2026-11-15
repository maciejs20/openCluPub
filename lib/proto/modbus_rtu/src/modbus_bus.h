#pragma once

// Bus-side logic of an RS485 Modbus RTU master without I/O: the bounded request queue of one bus (consumers submit
// a job and later take its result by ticket), the bus statistics, and the decisions of the bus owner (re-install the
// driver on a port change, which serial parameters to set before a transaction, the t3.5 gap before the next
// frame).  Pure logic; the owner (src/plugins/rs485/) keeps one queue and one statistics block per bus under its
// own lock.
//
// Queue invariants: tickets start at 1 and never take 0; a slot is Free, Queued, Active (at most one per bus,
// the transaction in flight) or Done (result not taken yet); next() takes the oldest Queued job (FIFO); a Done
// result not taken within the keep time is dropped by expire(); abort_all() ends every Queued and Active job with
// TxError::Aborted (the owner still takes the result).

#include <cstddef>
#include <cstdint>

#include "modbus_frame.h"
#include "modbus_slave.h"
#include "modbus_transaction.h"

namespace modbus_rtu
{

// "No GPIO" of a port without a DE line (same value as board_model::kNoGpio).
constexpr uint8_t kNoPin = 0xFF;

// One request of a consumer: the frame, the serial format of this transaction and the response timeout (OM
// ResponseTimeout, ms).  `owner` identifies the consumer (its results and its cancel).  `frame_space_chars` is the
// extra silence after this transaction, in characters of its format (GATE ModbusMasterFrameSpace 0-50; 0 = only t3.5).
struct Job
{
  uint8_t owner = 0;
  uint8_t frame_space_chars = 0;
  uint16_t timeout_ms = 300;
  SerialParams serial;
  Request request;
};

struct Result
{
  TxError error = TxError::None;
  Response response; // response.raw_exception for TxError::Exception
};

enum class SlotState : uint8_t
{
  Free = 0,
  Queued,
  Active,
  Done,
};

struct Slot
{
  SlotState state = SlotState::Free;
  uint32_t ticket = 0;
  uint32_t done_ms = 0;
  Job job;
  Result result;
};

enum class SubmitResult : uint8_t
{
  Ok = 0,
  Full,    // every slot is in use
  Invalid, // the request is not valid (request_valid)
  NoBus,   // the queue has no storage (the bus is off)
};

enum class TakeResult : uint8_t
{
  Pending = 0, // queued or in flight
  Done,        // result copied, slot freed
  Unknown,     // no such ticket (taken, cancelled, expired or aborted and dropped)
};

class BusQueue
{
public:
  // Uses `slots` (`cap` entries, owned by the caller) and frees them all.
  void init(Slot *slots, uint8_t cap);

  // Queues `job`; `ticket` set on Ok.
  SubmitResult submit(const Job &job, uint32_t &ticket);

  // Oldest queued job, now Active; nullptr when none is queued or one is already active.
  Slot *next();

  // Result of the active job `ticket` at `now_ms` (Done).
  void complete(uint32_t ticket, const Result &result, uint32_t now_ms);

  // Copies the result of `ticket` when done and frees its slot.
  TakeResult take(uint32_t ticket, Result &out);

  // Frees a queued or done job of `ticket` (an active one finishes and is dropped by expire()); false when unknown.
  bool cancel(uint32_t ticket);

  // Drops the done results older than `keep_ms`.
  void expire(uint32_t now_ms, uint32_t keep_ms);

  // Every queued and active job ends Aborted at `now_ms`.
  void abort_all(uint32_t now_ms);

  // Queued + active jobs.
  uint8_t in_flight() const;

private:
  Slot *find(uint32_t ticket);

  Slot *slots_ = nullptr;
  uint8_t cap_ = 0;
  uint32_t next_ticket_ = 1;
};

// Counters of one bus since its driver start (docs/api.md rs485[]).  Aborted transactions are not counted.
struct BusStats
{
  uint32_t tx_frames = 0;
  uint32_t rx_frames = 0;    // complete responses with a valid CRC (normal or exception)
  uint32_t timeouts = 0;
  uint32_t crc_errors = 0;
  uint32_t frame_errors = 0;
  uint32_t exceptions = 0;
  TxError last_error = TxError::None;
  uint32_t last_error_ms = 0; // valid with last_error != None
  uint8_t last_device = 0;    // unit address of the last error
};

// A request frame went out.
void stats_sent(BusStats &s);
// A transaction to `unit` ended with `e` at `now_ms`.
void stats_result(BusStats &s, TxError e, uint8_t unit, uint32_t now_ms);
// A request served in the slave role at `now_ms` (`unit` its address): a valid request counts as received (an
// exception reply also as an exception and the last error), a CRC or broken frame as that error.
void stats_served(BusStats &s, ServeResult r, uint8_t exception, uint8_t unit, uint32_t now_ms);
// Seconds since the last error at `now_ms` (0 without one).
uint32_t stats_error_age_s(const BusStats &s, uint32_t now_ms);

// State of a bus for the API (docs/api.md rs485[].state).
enum class BusState : uint8_t
{
  Off = 0,     // disabled in its file (or not configured)
  Ok,          // driver installed
  DriverError, // an ESP-IDF UART call failed (retried later)
  PinConflict, // its pins or UART unit collide with another plugin's claims
};

// API text: "off", "ok", "driver_error", "pin_conflict".
const char *bus_state_name(BusState s);

// State of a bus: off when disabled, a conflict wins over the driver, else the driver result.
BusState bus_state(bool enabled, bool conflict, bool driver_ok);

// Driver part of a bus configuration: a change of any field re-installs the driver.
struct PortConfig
{
  bool enabled = false;
  uint8_t uart = 1;
  uint8_t tx = kNoPin;
  uint8_t rx = kNoPin;
  uint8_t de = kNoPin;
};

// True when the driver of `a` must be removed and installed as `b`.
bool port_changed(const PortConfig &a, const PortConfig &b);

// True when the request's own frame may come back (no DE line drives the receiver off).
bool echo_possible(const PortConfig &p);

// Serial parameters to set before a transaction: bits of what differs from the last applied (all when none was).
constexpr uint8_t kSetBaud = 1;
constexpr uint8_t kSetParity = 2;
constexpr uint8_t kSetStop = 4;
uint8_t serial_changes(const SerialParams &last, bool last_valid, const SerialParams &next);

// True when the bus was silent for at least t3.5 of `s` plus `extra_chars` characters of `s` since `last_us` (the end
// of the previous frame; `extra_chars` is the frame space of the previous job).
bool gap_elapsed(uint32_t now_us, uint32_t last_us, const SerialParams &s, uint8_t extra_chars = 0);

} // namespace modbus_rtu
