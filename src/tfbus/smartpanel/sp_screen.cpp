// SmartPanel screen hand-off of the tfbus image (tfbus.h ui side, sp_host.h task side; docs/tfbus-spec.md §5.1,
// stage 1d-3): the model's snapshot goes to the ui task through a double buffer, the ui task's touch input goes to the
// model through a queue.  The model is touched only on the tfbus task; no mutex on its path.
//
// Snapshot: the tfbus task fills a staging snapshot (its own) at most every cfg::kTfbusSnapMinMs after a wake
// (tfbus_handoff SnapPacer) and, only when it differs from the published one, copies it into the free half of the
// double buffer under the sequence rules of tfbus_snap_seq.h (counter odd while writing).  The ui task copies the
// stable half into its own scratch (retried while it collides, cfg::kTfbusSnapCopyTries) and from there into the
// screen's copy, so a torn copy never reaches the screen.  The four snapshots are one PSRAM block; the counter and
// the flags are SRAM atomics (load and store only).
//
// Input: the ui task posts tfbus_handoff InputEvents into a FreeRTOS queue (SRAM, cfg::kTfbusInputQueueLen, never
// waiting; a full queue counts the event as dropped) and wakes the tfbus task, which hands every queued event to the
// model on its next wake.
//
// Threads: the screen_* functions of sp_host.h on the tfbus task (screen_init in setup() before it runs); the post_*
// functions and copy_smart_panel_snap() on the ui task; the read-outs on any task.

#include "tfbus/smartpanel/sp_host.h"
#include "tfbus/tfbus.h"

#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/psram.h"
#include "smartpanel_snap.h"
#include "tfbus/internal.h"
#include "tfbus_smartpanel.h"
#include "tfbus_snap_seq.h"
#include "tfbus_sp_input.h"
#include "tfbus_sp_screen.h"
#include "core/uptime.h"

namespace tfbus
{

namespace
{

constexpr const char *kTag = "tfbus";

// The four snapshots of the hand-off (one PSRAM block): the two halves of the double buffer, the tfbus task's
// staging copy and the ui task's scratch copy.
struct Buffers
{
  ::smartpanel::SmartPanelSnap halves[2];
  ::smartpanel::SmartPanelSnap stage;
  ::smartpanel::SmartPanelSnap scratch;
};

// The buffers (set once by screen_init() in setup(); nullptr without the screen or the model).
std::atomic<Buffers *> s_buf{nullptr};
// Sequence counter of the double buffer (tfbus_snap_seq.h); written by the tfbus task only.
std::atomic<uint32_t> s_seq{0};
// A snapshot was published since start (latched; the counter alone reads 0 / 1 again after its wrap).
std::atomic<bool> s_published{false};
// The touch input queue (created once by screen_init()).
std::atomic<QueueHandle_t> s_queue{nullptr};
// Touch inputs the queue refused; written by the ui task only (load and store), read by any task.
std::atomic<uint32_t> s_dropped{0};
// The configured type is SmartPanel and the start time of the snapshot time-out (written in setup()).
std::atomic<bool> s_type{false};
std::atomic<bool> s_model_ok{false};
std::atomic<uint32_t> s_start_ms{0};
std::atomic<bool> s_init{false};

// tfbus task only: the fill pacing and whether the first publication was measured.
handoff::SnapPacer s_pacer{cfg::kTfbusSnapMinMs};
bool s_measured = false;
// ui task only: the scratch copy may be torn (the last read gave up), so the next copy also takes the draw list.
bool s_scratch_torn = false;

// Monotonic clock in µs of the tfbus task.
int64_t now_us()
{
  return esp_timer_get_time();
}

// Monotonic clock in ms (the clock of the model and of millis()).
uint32_t now_ms()
{
  return static_cast<uint32_t>(now_us() / uptime::kUsPerMs);
}

// Queues `ev` without waiting and wakes the tfbus task; a full queue (or none) counts a user input as dropped (not the
// retried icon width, handoff::refused_counts_as_drop).  ui task.
bool post(const handoff::InputEvent &ev)
{
  const QueueHandle_t q = s_queue.load(std::memory_order_acquire);
  const bool ok = q != nullptr && xQueueSend(q, &ev, 0) == pdTRUE;
  if (!ok)
  {
    if (!handoff::refused_counts_as_drop(ev.kind))
    {
      return false;
    }
    s_dropped.store(s_dropped.load(std::memory_order_relaxed) + 1u, std::memory_order_relaxed);
    return false;
  }
  internal::wake_task();
  return true;
}

// Writes the staging snapshot into the free half and makes it the stable one (tfbus task).
void publish_stage(Buffers &b)
{
  handoff::SeqWriter w(s_seq);
  ::smartpanel::snap_copy(b.halves[w.begin()], b.stage);
  w.end();
  s_published.store(true, std::memory_order_relaxed);
}

// Copies the stable half into the scratch copy; a retry or a scratch left torn takes the draw list too (a torn
// attempt may have taken the new generation without the whole list).  ui task.
bool read_scratch(Buffers &b)
{
  uint32_t copied = 0;
  const bool ok = handoff::read_whole(
      s_seq, cfg::kTfbusSnapCopyTries,
      [&b](uint8_t half, uint8_t attempt) {
        const ::smartpanel::SmartPanelSnap &src = b.halves[half];
        ::smartpanel::snap_copy(b.scratch, src);
        if (attempt != 0 || s_scratch_torn)
        {
          ::smartpanel::draw_list_copy(b.scratch.panel.draw_list, src.panel.draw_list);
        }
      },
      copied);
  // Attempts were made (something is published) and none was whole: the scratch may be torn.
  s_scratch_torn = !ok && handoff::published(s_seq.load(std::memory_order_relaxed));
  return ok;
}

// The inputs of the fallback decision at now_ms.
handoff::ScreenFault fault_at(uint32_t now)
{
  handoff::ScreenState st;
  st.smartpanel_type = s_type.load(std::memory_order_relaxed);
  st.model = s_model_ok.load(std::memory_order_relaxed);
  st.uart_failed = internal::uart_state() == status::UartState::Failed;
  st.published = s_published.load(std::memory_order_relaxed);
  st.since_start_ms = s_init.load(std::memory_order_acquire) ? now - s_start_ms.load(std::memory_order_relaxed) : 0;
  return handoff::screen_fault(st, cfg::kTfbusSnapFirstMs);
}

} // namespace

namespace sp_host
{

// The type, the model, the start time, then (screen and model present) the buffers and the queue; a failed
// allocation leaves the screen without a snapshot (the time-out shows the service UI, logged here).
void screen_init(bool smartpanel_type, uint32_t now_ms_at)
{
  if constexpr (board::kFeatures.smartpanel)
  {
    s_type.store(smartpanel_type, std::memory_order_relaxed);
    s_model_ok.store(model() != nullptr, std::memory_order_relaxed);
    s_start_ms.store(now_ms_at, std::memory_order_relaxed);
    s_init.store(true, std::memory_order_release);
    if (!smartpanel_type || model() == nullptr || s_buf.load(std::memory_order_relaxed) != nullptr)
    {
      return;
    }
    void *mem = psram::allocate(sizeof(Buffers), "tfbus screen", kTag);
    const QueueHandle_t q = xQueueCreate(cfg::kTfbusInputQueueLen, sizeof(handoff::InputEvent));
    if (mem == nullptr || q == nullptr)
    {
      LOGE(kTag, "SmartPanel screen hand-off alloc failed (%u B, queue %s)", static_cast<unsigned>(sizeof(Buffers)),
           q == nullptr ? "none" : "ok");
      return;
    }
    s_queue.store(q, std::memory_order_release);
    s_buf.store(new (mem) Buffers{}, std::memory_order_release);
  }
}

// Every queued event into the model, in order.
void screen_input()
{
  smartpanel::Model *m = model();
  const QueueHandle_t q = s_queue.load(std::memory_order_acquire);
  if (m == nullptr || q == nullptr)
  {
    return;
  }
  handoff::InputEvent ev;
  while (xQueueReceive(q, &ev, 0) == pdTRUE)
  {
    (void)handoff::apply(ev, *m);
  }
}

// Paced fill into the staging copy; published only on a difference; the first publication timed once.
void screen_publish(uint32_t now)
{
  Buffers *b = s_buf.load(std::memory_order_acquire);
  smartpanel::Model *m = model();
  if (b == nullptr || m == nullptr || !s_pacer.on_wake(now))
  {
    return;
  }
  const int64_t t0 = now_us();
  m->fill(b->stage);
  const int64_t t1 = now_us();
  const bool first = !s_published.load(std::memory_order_relaxed);
  if (!first && !::smartpanel::snap_should_publish(b->stage, b->halves[handoff::stable_half(s_seq.load())]))
  {
    return;
  }
  publish_stage(*b);
  if (!s_measured)
  {
    s_measured = true;
    LOGI(kTag, "SmartPanel snapshot: fill %u us, copy %u us, %u B", static_cast<unsigned>(t1 - t0),
         static_cast<unsigned>(now_us() - t1), static_cast<unsigned>(sizeof(::smartpanel::SmartPanelSnap)));
  }
}

// The pacer's pending fill.
uint32_t screen_ms_to_next(uint32_t now)
{
  return s_buf.load(std::memory_order_relaxed) != nullptr ? s_pacer.ms_to_fill(now) : handoff::SnapPacer::kNone;
}

// The drop counter.
uint32_t screen_input_dropped()
{
  return s_dropped.load(std::memory_order_relaxed);
}

// The NoSnapshot fault of the fallback decision.
bool screen_no_snapshot(uint32_t now)
{
  return fault_at(now) == handoff::ScreenFault::NoSnapshot;
}

} // namespace sp_host

// The counter of the double buffer.
std::uint32_t smart_panel_snap_seq()
{
  return s_seq.load(std::memory_order_acquire);
}

// Scratch first, then the screen's copy: the screen never sees a torn snapshot.
bool copy_smart_panel_snap(::smartpanel::SmartPanelSnap &snap)
{
  Buffers *b = s_buf.load(std::memory_order_acquire);
  if (b == nullptr || !read_scratch(*b))
  {
    return false;
  }
  ::smartpanel::snap_copy(snap, b->scratch);
  return true;
}

// A checked key event.
bool post_smartpanel_key(std::uint8_t quarter, bool pressed, std::uint32_t now)
{
  handoff::InputEvent ev;
  return handoff::make_key(quarter, pressed, now, ev) && post(ev);
}

// LEFT / RIGHT only; another direction is not posted.
bool post_smartpanel_gesture(std::uint8_t swipe_dir, std::uint32_t now)
{
  handoff::InputEvent ev;
  return !handoff::make_swipe(swipe_dir, now, ev) || post(ev);
}

// A touch event.
bool post_smartpanel_touch(std::uint32_t now)
{
  return post(handoff::make_touch(now));
}

// The icon width event.
bool set_smartpanel_therm_icon_width(std::uint8_t px)
{
  return post(handoff::make_icon_width(px));
}

// The drop counter.
std::uint32_t smartpanel_input_dropped()
{
  return s_dropped.load(std::memory_order_relaxed);
}

// The fallback reason at the current time.
const char *smart_panel_screen_fault()
{
  return handoff::screen_fault_text(fault_at(now_ms()));
}

} // namespace tfbus
