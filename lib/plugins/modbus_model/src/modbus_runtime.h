#pragma once

// Run-time decisions of the Modbus plugin (docs/clu-plugins.md 16), free of the RS485 driver so they run in a native
// test:
//   - which module ports a channel may be bound to (reg_fits, binding_issue) and its direction (port_is_output),
//   - the request of a read and of a write, the value of a read response (build_read, build_write, decode_read),
//   - the value an input port takes (input_value: DIN from a bit, AnalogIN in volts within the port range),
//   - "no data" of an input channel (no_data_ms, input_tick) and its pause,
//   - what an output channel writes and when (output_want, write_due), with the output policy of the ESP32 plugin,
//   - the next channel of a bus (read_due, pick_next): writes first, file order, one transaction per bus,
//   - the error of a transaction for the page (channel_error).
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <cstddef>
#include <cstdint>

#include "channel_binding.h"
#include "grenton_devices.h"
#include "modbus_bus.h"
#include "modbus_config.h"
#include "mqtt_runtime.h"

namespace modbus_model
{

// --- Bindings ---

// Port roles of the MQTT plugin (DIN, value input, DOUT, AnalogOUT): one catalogue rule for both plugins.
using mqtt_model::PortRole;
using mqtt_model::port_role;

// True when a channel of register type `t` fits a port of role `role` with value kind `value`: coils feed a DIN or
// are driven by a DOUT; discrete inputs feed a DIN; holding registers feed a DIN or an AnalogIN, or are driven by a
// DOUT or an AnalogOUT; input registers feed a DIN or an AnalogIN.  Other value inputs (temperature, light, voltage)
// fit no channel.
bool reg_fits(modbus_rtu::RegisterType t, PortRole role, grenton::devices::ValueKind value);

// True for the roles a channel writes (DOUT, AnalogOUT); the others are read.
bool port_is_output(PortRole role);

// Irregularity of a port binding `target` against the channels `cfg`: None when the target names another plugin, a
// screen element or nothing; BadTarget, UnknownChannel, or KindMismatch when the register type does not fit the port.
plugins::BindingIssue binding_issue(const char *target, PortRole role, grenton::devices::ValueKind value,
                                    const Config &cfg);

// --- Requests and values ---

// True for coils and discrete inputs (one bit, no value format).
bool is_bit(modbus_rtu::RegisterType t);

// Read request of channel `ch`: FC 1 coils, 2 discrete inputs, 3 holding, 4 input registers; one bit or the
// registers of the value's width.
void build_read(const Channel &ch, modbus_rtu::Request &out);

// True when a write of channel `ch` needs the current register word first: a holding register value with a bit
// field (the other bits are kept, modbus_rtu::encode).
bool needs_current(const Channel &ch);

// Raw word of the read response `r` of channel `ch` (the registers in its endianness); 0 for a bit.
uint64_t response_raw(const Channel &ch, const modbus_rtu::Response &r);

// Write request of channel `ch` for `value`: a coil FC 5 (value != 0 = ON); a holding register FC 6 for one register,
// FC 16 for more, the value times the divisor (modbus_rtu::encode), merged into `current` with a bit field.  false
// for a value the format cannot hold, a non-finite value (NaN, inf: nothing is written, also not to a coil), or a
// channel that cannot be written (discrete, input registers).
bool build_write(const Channel &ch, double value, uint64_t current, modbus_rtu::Request &out);

// Value of the read response `r` of channel `ch`: the bit (0 / 1), or the decoded registers (raw / divisor).
// false for a response with too few data bytes.
bool decode_read(const Channel &ch, const modbus_rtu::Response &r, double &out);

// Value a port of role `role` takes from a decoded `value`: a DIN 1 for any value other than 0, else 0; a value input
// the value itself when within `range` (the port range, mqtt_model 12.4), else false (out of range, nothing posted).
// A non-finite value (NaN, inf) is refused for every role.
bool input_value(PortRole role, double value, mqtt_model::Range range, double &out);

// Error of a channel for the page; the transport errors keep their names (modbus_rtu::tx_error_name).
enum class ChannelError : uint8_t
{
  None = 0,
  Timeout,    // no response within the response timeout
  Crc,        // response with a wrong CRC
  Frame,      // broken or not matching response
  Exception,  // exception response (code in last_exception)
  Aborted,    // the bus was reconfigured or switched off with the request queued or in flight
  QueueFull,  // the bus queue refused the request
  BusOff,     // the bus is not running (switched off, missing, in conflict or its driver failed)
  OutOfRange, // the value read is outside the port range, or the value to write does not fit the format
};

// Channel error of a finished transaction.
ChannelError channel_error(modbus_rtu::TxError e);

// Channel error of a refused submit (Full -> QueueFull, NoBus / Invalid -> BusOff).
ChannelError submit_error(modbus_rtu::SubmitResult r);

// API text: "none", "timeout", "crc", "frame", "exception", "aborted", "queue_full", "bus_off", "out_of_range".
const char *channel_error_name(ChannelError e);

// --- Input channel: "no data" ---

// Time without a valid answer after which an input channel is "no data": max(3 x period, 10 s).
uint32_t no_data_ms(uint32_t period_ms);

struct InputState
{
  bool has_value = false; // a valid value arrived and did not time out
  uint32_t last_ms = 0;   // time of the last valid value
};

enum class InputEvent : uint8_t
{
  None = 0,
  NoData, // the time passed: the port goes to "no data" (once)
};

// A valid value arrived at `now_ms`.
void input_received(InputState &s, uint32_t now_ms);

// NoData once when more than no_data_ms(period_ms) passed since the last valid value (exactly that time is still
// data); afterwards the state has no value until the next one.  A paused channel never times out.
InputEvent input_tick(InputState &s, uint32_t now_ms, uint32_t period_ms, bool paused);

// A paused channel was resumed: a channel with a value starts a whole new window.
void input_resume(InputState &s, uint32_t now_ms);

// True when the channel counts as "no data" on the dashboard: a bound input, not paused, without a valid value.
bool counts_no_data(bool bound_input, bool paused, const InputState &s);

// --- Output channel ---

struct OutputState
{
  bool started = false;   // the power-up decision was made (output policy PowerUp)
  bool written = false;   // `last` was written
  double last = 0;        // value of the last good write
  uint32_t last_ms = 0;   // time of the last good write
  bool failed = false;    // the last write failed
  uint32_t fail_ms = 0;   // time of that failure
};

// Value output channel `s` should hold now, by the output policy of the ESP32 plugin (plugins::output_action): at
// the first call without Lua 0 (an output starts off), later without Lua nothing (keep), with Lua `port_value`.
// Returns false when nothing is to be written.
bool output_want(OutputState &s, bool lua_loaded, double port_value, double &want);

// True when `want` has to be written at `now_ms`: never written, different from the last good write, or the period
// (> 0) passed since it; a failed write waits `retry_ms` first.  A paused channel writes nothing.
bool write_due(const OutputState &s, double want, uint32_t period_ms, uint32_t retry_ms, uint32_t now_ms, bool paused);

// A write of `value` succeeded / failed at `now_ms`.
void write_done(OutputState &s, double value, uint32_t now_ms);
void write_failed(OutputState &s, uint32_t now_ms);

// A paused output was resumed: the next check writes the current value once, even an equal one.
void output_resume(OutputState &s);

// --- Scheduling ---

// True when an input channel read at `last_ms` (`ever` false: never) is due at `now_ms` with `period_ms` (0 = read
// again at once, in turn with the other channels of the bus).  After a failed read (`failed`) it waits at least
// `retry_ms`, so a dead device or a switched-off bus is not asked at every step.
bool read_due(bool ever, uint32_t last_ms, uint32_t period_ms, uint32_t now_ms, bool failed, uint32_t retry_ms);

// One channel as the scheduler sees it.
struct Candidate
{
  uint8_t bus = 0;    // bus index of the channel
  bool busy = false;  // its request is queued or in flight
  bool write = false; // a write is due
  bool read = false;  // a read is due
};

// Next channel of bus `bus` among `n` candidates (file order), or -1: none while any channel of the bus is busy (one
// transaction at a time); else the first due write in file order; else the first due read after index `after` (in
// turn, so a channel read at every step does not starve the others).
int pick_next(const Candidate *c, uint8_t n, uint8_t bus, uint8_t after);

// Time in ms (rounded up) that `len` bytes need on the wire with `s`: 1 start, 8 data, parity and stop bits per
// character.  0 for a zero baud rate.
uint32_t tx_wire_ms(const modbus_rtu::SerialParams &s, std::size_t len);

// Deadline of the transmitter for a frame of `len` bytes: its wire time plus `slack_ms` (the firmware passes
// cfg::kRs485TxSlackMs); independent of the response timeout of the job (Z-863 A4-01).
uint32_t tx_budget_ms(const modbus_rtu::SerialParams &s, std::size_t len, uint32_t slack_ms);

// True when the transmitter has been busy longer than `budget_ms` (`elapsed_ms` since the write).
bool tx_overdue(uint32_t elapsed_ms, uint32_t budget_ms);

} // namespace modbus_model
