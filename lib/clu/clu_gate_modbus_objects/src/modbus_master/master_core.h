#pragma once

// Purpose: object logic shared by the GATE Modbus master objects ModbusRTU (class 203) and ModbusClient (class 205,
// docs/gate-modbus/modbus.md 4: the same register features, only the transport differs, M:6039-6042): the value
// state of one object, the getters and setters by ModbusRTU feature index, the start and the end of a transfer
// (pending flags, request, decode, ErrorCode, events).  The transports (one RS-485 queue, TCP connections) stay in
// rtu_object.cpp and client_object.cpp.
// Only from the grenton task (and the main thread of a native test).

#include <cstdint>

#include "modbus_bus.h"
#include "modbus_rtu/rtu_model.h"

struct lua_State;

namespace gate_objects::master
{

// Configuration, value state and pending work of one master object.
struct State
{
  rtu::Config config;
  rtu::Pending pending;
  double value = 0;
  double raw = 0;
  double write_value = 0;
  std::uint64_t raw_word = 0;
  std::int16_t error = rtu::kErrNone;
  bool valid = false;
};

// Pushes `v` as a Lua integer when it is whole and fits, else as a number.
void push_number(lua_State *state, double v);

// True for the reading actions (initial read, ReadValue, poll).
bool is_read(rtu::Action a);

// Getter of ModbusRTU feature `index` of `o` (Divisor "0" for coils, discrete inputs and float, Value, RawValue,
// IsValueValid, ErrorCode, the configuration with the readback rules): pushes one value and returns 1; -1 for
// InitialValue (set only) and indices without a getter.
int push_feature(lua_State *state, const State &o, int index);

// Setter of ModbusRTU feature `index` (0-21) of `o` with the value at stack index 3: values of the OM range are
// stored, others change nothing (Z-531, Z-550); a new RefreshInterval starts its period now.  Pushes nil and returns
// 1; -1 for the get-only features.
int write_feature(lua_State *state, State &o, int index);

// Takes the pending flag of `a` off `p` (the transfer starts at `now_ms`).
void take_pending(rtu::Pending &p, rtu::Action a, std::uint32_t now_ms);

// Puts the pending flag of `a` back (the transport was busy; the transfer is retried on the next step).
void restore_pending(rtu::Pending &p, rtu::Action a);

// Request of `a` for `o` and the state a successful write leaves; false when it cannot be built (ErrorCode -6).
// `any_unit` (Modbus TCP) takes every DeviceAddress 0-255 as the unit id; otherwise the RTU units 1-247 (0 only for
// writes, the broadcast).
bool build(const State &o, rtu::Action a, modbus_rtu::Request &req, rtu::Decoded &after, bool any_unit = false);

// Ends transfer `a` of `o` (`slot`) with `code`; `got` is the new state on success.  A failed read clears IsValueValid
// (Z-534); a failed write keeps the value state.  Raises the events of rtu::finish_events in their order.
void complete(lua_State *state, int slot, State &o, rtu::Action a, std::int16_t code, const rtu::Decoded &got);

// Ends transfer `a` of `o` (`slot`) with the transport's `result`: ErrorCode of rtu::error_code, a read answer
// decoded (-6 when the format is not usable), then complete().  `after` is the state a successful write leaves.
void finish(lua_State *state, int slot, State &o, rtu::Action a, const modbus_rtu::Result &result,
            const rtu::Decoded &after);

} // namespace gate_objects::master
