#pragma once

// Touch input of the SmartPanel screen into the SMART_PANEL_FM_4 module model of the tfbus image (docs/tfbus-spec.md
// §5.1): the event the ui task queues for the tfbus task, its checked constructors and the call that hands it to the
// model (Model::key, gesture, touch, set_therm_icon_width with the event's time).  The screen posts the module's
// touch quarters, not button numbers: the model maps a quarter to the button of the shown page itself
// (`page_quarter_button` 0x7240).
//
// Threads: the make_* functions on the ui task, apply() on the tfbus task (the model's only caller); no state.

#include <cstdint>

#include "tfbus_smartpanel.h"

namespace tfbus::handoff
{

// What an input event carries.
enum class InputKind : uint8_t
{
  Key,       // quarter `arg` 0..3 pressed / released
  Gesture,   // classified gesture, `arg` a smartpanel::Gesture code
  Touch,     // some key is touched (the proximity pause, Model::touch)
  IconWidth  // width in px of the custom icon drawn on the thermostat page (`arg`)
};

// One queued input event (8 bytes, copied by value through the queue).
struct InputEvent
{
  InputKind kind = InputKind::Touch;
  uint8_t arg = 0;
  bool pressed = false;
  uint32_t ms = 0;  // time of the event on the monotonic ms clock the tfbus task uses
};

// Screen fields 0..3 (0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right, smartpanel_ui::field_index_at) are the
// module's quarters 0..3 (`page_quarter_button` 0x7240: quarter q shows Object_{q+1} of the page, the CLU's
// top-left, top-right, bottom-left, bottom-right order of the stage-4 screen).
constexpr uint8_t kQuarters = 4;

// A key event of quarter `quarter` (0..3); false (and `out` unchanged) for another quarter.
bool make_key(uint8_t quarter, bool pressed, uint32_t ms, InputEvent &out) noexcept;

// The gesture of a screen swipe in direction `swipe_dir` (smartpanel_ui order 0 up, 1 down, 2 left, 3 right); false
// when the direction is not posted: only LEFT and RIGHT swipes enter the model (A-127, operator 2026-10-24).
bool make_swipe(uint8_t swipe_dir, uint32_t ms, InputEvent &out) noexcept;

// A touch event (Model::touch).
InputEvent make_touch(uint32_t ms) noexcept;

// The thermostat icon width event (Model::set_therm_icon_width).
InputEvent make_icon_width(uint8_t px) noexcept;

// Hands `ev` to `model`; false for an event no constructor makes (a quarter above 3, an unknown gesture or kind),
// which changes nothing.
bool apply(const InputEvent &ev, smartpanel::Model &model) noexcept;

// True when a refused post of `kind` is a lost user input (counted as dropped, red frame): Key, Gesture, Touch.  The
// thermostat icon width is no user input and the screen retries it on its next tick, so it never counts (A6-07).
constexpr bool refused_counts_as_drop(InputKind kind) noexcept
{
  return kind != InputKind::IconWidth;
}

// Counts the events the queue refused (full): the screen shows a refused event like a dropped input of the CLU
// image (red frame), the dashboard shows the count.
struct DropCount
{
  uint32_t dropped = 0;

  // Counts one refused post; returns `accepted` so a call wraps the post.
  bool note(bool accepted) noexcept
  {
    if (!accepted)
    {
      ++dropped;
    }
    return accepted;
  }
};

} // namespace tfbus::handoff
