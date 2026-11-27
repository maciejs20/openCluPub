#pragma once

// Per-loop decisions of an MQTT input channel that drives a module port with levels and press gestures
// (mqtt_gesture.h): how a decoded message is taken, which post a port may make this loop, and when a settings reload or
// a binding change owes a port its release.  The plugin (src/plugins/mqtt) only reads its state, calls these and posts.
//
// Pure logic: callable from any task; the objects passed are used by one task at a time (their owner).

#include <cstdint>

#include "mqtt_gesture.h"
#include "mqtt_payload.h"
#include "mqtt_runtime.h"

namespace mqtt_model
{

// How a decoded message was taken.
enum class MessageTake : uint8_t
{
  Rejected = 0, // `err` is not Ok (a decode error, or GestureBusy for a full gesture queue)
  Gesture,      // a gesture was started or queued in the run (or only shown: the channel does not drive its port)
  Level,        // a binary level: the run was cancelled; the caller offers the level
  Number,       // a number for a value port
};

// A decoded message of an input channel.
struct InputMessage
{
  Decoded d;                       // decoded value (valid with err Ok)
  DecodeError err = DecodeError::Ok; // decode result
  Target target = Target::Binary;  // how it was decoded
  bool drives_port = false;        // input_takes_message(): the channel hands values to its port
};

// Gesture settings of the plugin (cfg::kMqttGesture*).
struct GestureConfig
{
  GestureTimes times;
  uint8_t depth = 0; // queue depth behind the running gesture
};

// Takes message `m`.  A gesture of a driving channel is offered to `run` with its press time and the queue depth of
// `conf`; an Overflow turns `m.err` into GestureBusy and the message is Rejected.  A level of a binary target cancels
// `run`.  Returns what the caller does next.
MessageTake take_message(InputMessage &m, GestureRun &run, const GestureConfig &conf);

// True when a binary port (`binary`) may post a gesture edge this loop: not while a settings reload still owes it a
// release (`owed`), which must reach the port first.
bool gesture_turn(bool binary, bool owed);

// True when a port may post its pending level or value after the gesture step: not while it is owed a release (binary
// only) and not while a gesture runs (`gesture_active`), which owns the port; a replayed level waits for its release.
bool level_turn(bool binary, bool owed, bool gesture_active);

// True when the gesture holds a posted press (Pressed or ReleaseDue): the port sits at 1 because of it.
bool held_press(const GestureRun &run);

// True when the last level posted to the port is 1.
bool level_high(const Delivery &d);

// Binding of a channel to a binary port: bound to a binary input, and that port (module `sn`, input `din`).
struct BinaryPort
{
  bool bound = false;
  uint32_t sn = 0;
  uint8_t din = 0;
};

// True when the binding left the binary port `was`: it was bound and now is unbound or another port.
bool port_left(const BinaryPort &was, const BinaryPort &now);

// True when a binding change from `was` to `now` owes the old port a release: it was bound, it is not any more or is
// another port now, and the port sits at 1 (`held` gesture press or `high` level).
bool rebind_owes_release(const BinaryPort &was, const BinaryPort &now, bool held, bool high);

// Lua was loaded again: the new objects start released, so a held gesture press needs no release; the run is dropped,
// and after a held press the delivery starts clean (no replay of a level the port never had).  Any other run is
// dropped with the delivery kept (its last level is replayed as for every input).
void gesture_lua_reload(GestureRun &run, Delivery &d);

} // namespace mqtt_model
