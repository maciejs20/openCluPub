// Per-loop decisions of an MQTT input port (mqtt_port_step.h).  Pure logic, part of lib/plugins/mqtt_model.

#include "mqtt_port_step.h"

namespace mqtt_model
{

// Errors first, then gesture, binary level, number.
MessageTake take_message(InputMessage &m, GestureRun &run, const GestureConfig &conf)
{
  if (m.err != DecodeError::Ok)
  {
    return MessageTake::Rejected;
  }
  if (m.d.gesture != GestureKind::None)
  {
    if (m.drives_port && gesture_offer(run, gesture_press_ms(m.d.gesture, m.d.hold_s, conf.times), conf.depth) ==
                             GestureOffer::Overflow)
    {
      m.err = DecodeError::GestureBusy;
      return MessageTake::Rejected;
    }
    return MessageTake::Gesture;
  }
  if (m.target == Target::Number)
  {
    return MessageTake::Number;
  }
  gesture_cancel(run);
  return MessageTake::Level;
}

// Only a binary port can be owed a release.
bool gesture_turn(bool binary, bool owed)
{
  return binary && !owed;
}

// Blocked by an owed release or a running gesture.
bool level_turn(bool binary, bool owed, bool gesture_active)
{
  return !(binary && owed) && !gesture_active;
}

// A posted press not yet released.
bool held_press(const GestureRun &run)
{
  return run.phase == GesturePhase::Pressed || run.phase == GesturePhase::ReleaseDue;
}

// Last posted level.
bool level_high(const Delivery &d)
{
  return d.has_last && d.last != 0.0;
}

// Bound before, not to the same port now.
bool port_left(const BinaryPort &was, const BinaryPort &now)
{
  return was.bound && (!now.bound || now.sn != was.sn || now.din != was.din);
}

// The old port is left at 1.
bool rebind_owes_release(const BinaryPort &was, const BinaryPort &now, bool held, bool high)
{
  return port_left(was, now) && (held || high);
}

// No edge to the new objects.
void gesture_lua_reload(GestureRun &run, Delivery &d)
{
  if (held_press(run))
  {
    d = Delivery{};
  }
  gesture_cancel(run);
}

} // namespace mqtt_model
