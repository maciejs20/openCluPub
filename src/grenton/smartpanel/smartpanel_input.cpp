// SmartPanel input queue of the grenton module: the ui task posts button, gesture and touch-presence events
// (smartpanel_api.h) without waiting, the grenton task drains them (panel_hooks.cpp).  The queue and its storage
// are static buffers in internal RAM; the lost-input counter is an SRAM atomic (fetch_add on Xtensa).  It also keeps
// the failed key action counters and their sequence, which the ui task follows to show the red error frame.

#include "grenton/smartpanel/panel_internal.h"

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>

#include "app/app_config.h"

namespace grenton
{
namespace
{
// Queue handle: created once in grenton::start(), then read by the ui and grenton tasks.
QueueHandle_t s_queue = nullptr;
StaticQueue_t s_queue_buf{};
std::uint8_t s_storage[cfg::kSmartPanelInputQueueLen * sizeof(SmartPanelInputEvent)]{};
// SmartPanel inputs the ui task could not post (input queue full, Z-155), since start.  Incremented by the ui
// task, read by the grenton task (publish_status()).
std::atomic<std::uint32_t> s_dropped{0};
// Failed SmartPanel key actions of any cause (red error frame): incremented by the ui task (queue refused a press)
// and the grenton task (press not delivered, key handler failed), read by the ui task.  SRAM atomic (fetch_add).
std::atomic<std::uint32_t> s_key_fail_seq{0};
// Button presses the grenton task could not deliver (no Lua, no PANEL_BUTTON), failed key handlers and failed
// remote calls of key handlers, since start.  Written by the grenton task, read by it for the status snapshot.
std::atomic<std::uint32_t> s_key_undelivered{0};
std::atomic<std::uint32_t> s_key_handler_errors{0};
std::atomic<std::uint32_t> s_key_remote_failed{0};
} // namespace

// Enqueues a SmartPanel input event from the ui task without waiting; false when full or not created.
bool post_smartpanel_input(const SmartPanelInputEvent &ev)
{
  if (s_queue == nullptr)
  {
    return false;
  }
  return xQueueSend(s_queue, &ev, 0) == pdPASS;
}

// Enqueues a SmartPanel button press or release event.  Ui task.
bool post_smartpanel_button(std::uint8_t button_nr, bool pressed, bool big_icon)
{
  SmartPanelInputEvent ev;
  ev.kind = SmartPanelEventKind::Button;
  ev.button_nr = button_nr;
  ev.value = pressed;
  ev.big_icon = big_icon;
  return post_smartpanel_input(ev);
}

// Enqueues a SmartPanel gesture event.  Ui task.
bool post_smartpanel_gesture(std::uint8_t gesture_dir)
{
  SmartPanelInputEvent ev;
  ev.kind = SmartPanelEventKind::Gesture;
  ev.gesture_dir = gesture_dir;
  return post_smartpanel_input(ev);
}

// Enqueues a SmartPanel touch presence (display wake / proximity) event.  Ui task.
bool post_smartpanel_touch_presence()
{
  SmartPanelInputEvent ev;
  ev.kind = SmartPanelEventKind::TouchPresence;
  return post_smartpanel_input(ev);
}

// Counts one SmartPanel input lost because the input queue was full (Z-155).  Ui task.
void note_smartpanel_input_dropped()
{
  s_dropped.fetch_add(1, std::memory_order_relaxed);
}

// Counts one failed SmartPanel key action: the ui shows the red error frame.  Any task, never waits.
void note_smartpanel_key_failed()
{
  s_key_fail_seq.fetch_add(1, std::memory_order_relaxed);
}

// Sequence of failed SmartPanel key actions since start.  Any task.
std::uint32_t smartpanel_key_fail_seq()
{
  return s_key_fail_seq.load(std::memory_order_relaxed);
}

namespace internal
{

// Counts a button press the grenton task could not deliver and raises the red frame.  Grenton task.
void note_key_undelivered()
{
  s_key_undelivered.fetch_add(1, std::memory_order_relaxed);
  note_smartpanel_key_failed();
}

// Counts a failed handler of a SmartPanel key event and raises the red frame.  Grenton task.
void note_key_handler_error()
{
  s_key_handler_errors.fetch_add(1, std::memory_order_relaxed);
  note_smartpanel_key_failed();
}

// Counts a failed remote call of a SmartPanel key handler and raises the red frame.  Grenton task.
void note_key_remote_failed()
{
  s_key_remote_failed.fetch_add(1, std::memory_order_relaxed);
  note_smartpanel_key_failed();
}

// Failed remote calls of SmartPanel key handlers since start.  Any task.
std::uint32_t key_remote_failed()
{
  return s_key_remote_failed.load(std::memory_order_relaxed);
}

// Button presses not delivered since start.  Any task.
std::uint32_t key_undelivered()
{
  return s_key_undelivered.load(std::memory_order_relaxed);
}

// Failed SmartPanel key handlers since start.  Any task.
std::uint32_t key_handler_errors()
{
  return s_key_handler_errors.load(std::memory_order_relaxed);
}

// Creates the input queue once (static buffer).  grenton::start().
void create_input_queue()
{
  if (s_queue == nullptr)
  {
    s_queue = xQueueCreateStatic(static_cast<UBaseType_t>(cfg::kSmartPanelInputQueueLen),
                                 sizeof(SmartPanelInputEvent), s_storage, &s_queue_buf);
  }
}

// Dequeues a SmartPanel input event; returns false if the queue is empty.  Grenton task.
bool take_smartpanel_input(SmartPanelInputEvent &ev)
{
  if (s_queue == nullptr)
  {
    return false;
  }
  return xQueueReceive(s_queue, &ev, 0) == pdPASS;
}

// SmartPanel inputs lost on a full queue since start (Z-155).  Any task.
std::uint32_t input_dropped()
{
  return s_dropped.load(std::memory_order_relaxed);
}

} // namespace internal
} // namespace grenton
