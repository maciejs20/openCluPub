// Touch input events of the SmartPanel screen (tfbus_sp_input.h): the checked constructors and the hand-off to the
// module model.
#include "tfbus_sp_input.h"

namespace tfbus::handoff
{

namespace
{

// smartpanel_ui swipe directions (TouchStateMachine gesture_dir).
constexpr uint8_t kSwipeLeft = 2;
constexpr uint8_t kSwipeRight = 3;

// True when `code` is one of the four classified gesture codes of `gest_on_event` 0x8004 (Proximity is not an input
// of the screen: it comes with the proximity sensor of stage 1e).
constexpr bool gesture_code(uint8_t code) noexcept
{
  using G = smartpanel::Gesture;
  return code == static_cast<uint8_t>(G::Up) || code == static_cast<uint8_t>(G::Down) ||
         code == static_cast<uint8_t>(G::Left) || code == static_cast<uint8_t>(G::Right);
}

} // namespace

// Only quarters 0..3.
bool make_key(uint8_t quarter, bool pressed, uint32_t ms, InputEvent &out) noexcept
{
  if (quarter >= kQuarters)
  {
    return false;
  }
  out = InputEvent{InputKind::Key, quarter, pressed, ms};
  return true;
}

// LEFT and RIGHT only; UP and DOWN swipes are not posted.
bool make_swipe(uint8_t swipe_dir, uint32_t ms, InputEvent &out) noexcept
{
  smartpanel::Gesture g;
  if (swipe_dir == kSwipeLeft)
  {
    g = smartpanel::Gesture::Left;
  }
  else if (swipe_dir == kSwipeRight)
  {
    g = smartpanel::Gesture::Right;
  }
  else
  {
    return false;
  }
  out = InputEvent{InputKind::Gesture, static_cast<uint8_t>(g), false, ms};
  return true;
}

// No argument.
InputEvent make_touch(uint32_t ms) noexcept
{
  return InputEvent{InputKind::Touch, 0, false, ms};
}

// The width in the argument; the time is not used.
InputEvent make_icon_width(uint8_t px) noexcept
{
  return InputEvent{InputKind::IconWidth, px, false, 0};
}

// One model call per kind; arguments checked again (the queue carries plain bytes).
bool apply(const InputEvent &ev, smartpanel::Model &model) noexcept
{
  switch (ev.kind)
  {
  case InputKind::Key:
    if (ev.arg >= kQuarters)
    {
      return false;
    }
    model.key(ev.arg, ev.pressed, ev.ms);
    return true;
  case InputKind::Gesture:
    if (!gesture_code(ev.arg))
    {
      return false;
    }
    model.gesture(static_cast<smartpanel::Gesture>(ev.arg), ev.ms);
    return true;
  case InputKind::Touch:
    model.touch(ev.ms);
    return true;
  case InputKind::IconWidth:
    model.set_therm_icon_width(ev.arg);
    return true;
  }
  return false;
}

} // namespace tfbus::handoff
