// The tfbus task (internal.h, docs/tfbus-spec.md §5.2-§5.4): installs the TF-Bus UART on core 1, waits on its event
// queue until the next link or model deadline, feeds every received byte with its time through the owner rules
// (tfbus_link tfbus_owner.h) to the link and the type model, sends their frames through the transmit guard
// (tfbus_guard) and keeps the statistics (tfbus_stats).  The only reader and writer of the TF-Bus UART, and the only
// task that touches the type model (no lock; other tasks see it only through the published snapshot).
//
// The type model: the SmartPanel model (src/tfbus/smartpanel/sp_host.h) when the configured type is SmartPanel and
// the image has its model (internal::kModels), else the listen-only module.  Without memory for the model the UART is
// not started (UartState::NoMemory, a dashboard anomaly).
//
// The SmartPanel screen (stage 1d-3, src/tfbus/smartpanel/sp_screen.cpp): every wake first hands the screen's queued
// touch input to the model and, after the replies of the wake, fills the screen's snapshot when due; wake_task() lets
// a posted input end the event wait (a wake semaphore in a queue set with the UART event queue, Z-839).
//
// Frames end by their length and XOR only (Z-808): the RX time-out event is just a wake-up.  The task state lives in
// one PSRAM block written and read only by this task; the web gets a snapshot every cfg::kTfbusPublishMs through the
// double buffer of status.cpp.

#include "tfbus/internal.h"

#include <esp_timer.h>
#include <freertos/semphr.h>

#include <atomic>
#include <cstring>
#include <new>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "core/task_start.h"
#include "tfbus/smartpanel/sp_host.h"
#include "tfbus/store/copy_store.h"
#include "tfbus_guard.h"
#include "tfbus_link.h"
#include "tfbus_listen_module.h"
#include "tfbus_module_type.h"
#include "tfbus_owner.h"
#include "tfbus_stats.h"
#include "tfbus_watch.h"
#include "core/uptime.h"
#include "ms_clock.h"

namespace tfbus::internal
{

namespace
{

constexpr const char *kTag = "tfbus";

// Monotonic time in µs and in ms (wraps after 49 days like the link's clock expects).
uint64_t now_us()
{
  return static_cast<uint64_t>(esp_timer_get_time());
}

// Milliseconds of the monotonic clock, as the link reads time.
uint32_t now_ms()
{
  return static_cast<uint32_t>(esp_timer_get_time() / uptime::kUsPerMs);
}

struct Rt;

// Log lines of the task that wait until the line is quiet (Z-838: a log call can block on the log mutex up to
// kLogLockWaitMs, so none runs while bytes or events wait); one bit each, emitted lowest bit first.
enum PendingLog : uint8_t
{
  kLogAddressed = 1u << 0,    // value: the new address
  kLogAddressLost = 1u << 1,  // value: the lost address
  kLogReset = 1u << 2,
  kLogNoClu = 1u << 3,
  kLogCluBack = 1u << 4,
};

// The link's reply sink: every frame goes through the guard; an allowed one is written, timed and checked.
struct Sink final : link::ReplySink
{
  Rt *rt = nullptr;

  // Transmits one frame of the link (tfbus task, inside Link::on_byte or Link::poll).
  void send(const link::Frame &frame) noexcept override;
};

// Everything the task owns.
struct Rt
{
  link::ListenModule listen;
  // The type model (PSRAM, owned by its host), nullptr for a listen-only type.
  link::TypeModel *type;
  Sink sink;
  link::Link link;
  link::Owner owner;
  guard::Guard guard;
  stats::Stats stats;
  // Upper bound of the arrival of the UART event whose bytes are being fed (guard::arrival_upper_bound, Z-838).
  uint64_t event_us = 0;
  // Time the current loop pass started its work (the previous event wait returned).
  uint64_t loop_start_us = 0;
  // PendingLog bits waiting for a quiet line, and the address values of the address lines.
  uint8_t pending_logs = 0;
  uint8_t log_addressed = 0;
  uint8_t log_lost = 0;
  // Reason of the frames the link sends now: a Reply while bytes are fed, the SEEK reply while it is polled.
  guard::Reason reason = guard::Reason::Reply;
  uint8_t address = link::kUnassigned;
  // The configured type has its model in the image (status::transmits): TX and DE on the UART, the guard open.
  bool transmit = false;
  bool trip_logged = false;
  // Snapshot fields the link and the statistics do not keep.
  status::UartState uart = status::UartState::Starting;
  uint32_t address_losses = 0;
  uint32_t last_frame_ms = status::kNever;
  uint32_t xor_rise_ms = status::kNever;
  uint8_t zero_waits = 0;     // event waits of 0 ms in a row (status::limit_zero_waits)
  status::RiseTracker rises;  // stamps rises of the counters the dashboard reports while rising (snapshot time)
  uint32_t next_publish_ms = 0;
  // SmartPanel NO CLU as last published (its change is logged once).
  bool no_clu = false;
  // Settings copy for a live sensor-value change (PSRAM, SmartPanel model only; nullptr otherwise).
  settings::Settings *cfg = nullptr;

  // The link of the configured type and serial number on the type model (started at the model's tick 0) or on the
  // listen module; the guard at the configured rate.
  Rt(const Params &p, const guard::Config &g, link::TypeModel *m)
      : type(m), link(p.serial, status::identity_of(p.module), m != nullptr ? static_cast<link::Module &>(*m) : listen,
                      sink, m != nullptr ? m->tick_origin() : now_ms()),
        owner(link, m), guard(g), transmit(g.transmit)
  {
    sink.rt = this;
  }
};

QueueHandle_t s_events = nullptr;
// Wake of wake_task() (Z-839): a binary semaphore outside the UART event queue, so a wake never takes a slot a
// UART_DATA event needs; the task waits on the set of both (set once the UART is up; nullptr when the set could not
// be made: the task then waits on the event queue alone and a wake waits for the next event or the time-out).
std::atomic<SemaphoreHandle_t> s_wake{nullptr};
QueueSetHandle_t s_set = nullptr;
Rt *s_rt = nullptr;
Params s_params;

// Guard trip: the line back to receive only (DE low and held, TX a plain GPIO), counted and logged once.
void on_trip(Rt &rt)
{
  ++rt.stats.counters.guard_trips;
  const esp_err_t err = uart_force_receive();
  if (!rt.trip_logged)
  {
    rt.trip_logged = true;
    LOGE(kTag, "transmit guard tripped after %u us: DE held low, transmitter stopped (%s)",
         static_cast<unsigned>(rt.guard.last_tx_us()), esp_err_to_name(err));
  }
}

// Guard first; a Reply opens its window at the receive time of the request, so a reply later than the window after
// the request's last byte is refused (counted as late, its latency still recorded).  Then write, TX done (bounded by
// the limit at the configured line rate), trip check or closing of a timed-out wait, own echo dropped.
void Sink::send(const link::Frame &frame) noexcept
{
  Rt &r = *rt;
  supervisor::mark(supervisor::Task::Tfbus, supervisor::Stage::TfbusTx);
  if (r.reason == guard::Reason::Reply)
  {
    r.guard.on_request(r.event_us);
  }
  const uint64_t start = now_us();
  const guard::Verdict verdict = r.guard.may_send(r.reason, frame.len, start);
  if (guard::latency_counts(r.reason, verdict))
  {
    r.stats.latency.add(static_cast<uint32_t>(start - r.event_us));
  }
  if (verdict != guard::Verdict::Ok)
  {
    ++r.stats.counters.sends_refused;
    r.stats.counters.replies_late += verdict == guard::Verdict::OutsideWindow ? 1u : 0u;
    return;
  }
  r.guard.on_tx_start(frame.len, start);
  const int written = uart_write(frame.bytes.data(), frame.len);
  const esp_err_t done = uart_wait_tx_done(guard::tx_wait_ms(frame.len, s_params.baud, cfg::kTfbusGuardMarginUs));
  const guard::TxEnd end = r.guard.end_tx(done == ESP_OK, now_us());
  r.stats.counters.tx_wait_timeouts += end.wait_timeout ? 1u : 0u;
  if (end.trip != guard::Trip::None)
  {
    on_trip(r);
    return;
  }
  const bool flushed = uart_flush_input();
  if (written == frame.len)
  {
    ++r.stats.counters.replies_sent;
    r.stats.counters.broadcast_replies += r.link.last_frame().addr() == link::kBroadcast ? 1u : 0u;
  }
  else
  {
    // A refused or short write: the CLU gets a cut frame or none (Z-933, U-09); the dashboard shows uart_errors.
    ++r.stats.counters.uart_errors;
  }
  r.stats.counters.uart_errors += flushed ? 0u : 1u;
}

// Counts a change of the own address; its log line waits for a quiet line (Z-838).
void watch_address(Rt &rt)
{
  const uint8_t now = rt.link.address();
  switch (status::address_event(rt.address, now))
  {
  case status::AddressEvent::None:
    return;
  case status::AddressEvent::Addressed:
  case status::AddressEvent::Changed:
    rt.pending_logs |= kLogAddressed;
    rt.log_addressed = now;
    break;
  case status::AddressEvent::Lost:
    ++rt.address_losses;
    rt.pending_logs |= kLogAddressLost;
    rt.log_lost = rt.address;
    break;
  }
  rt.address = now;
}

// One complete frame: counted; a frame for us (own address or broadcast before the frame changed it); a reset request
// (RESET 0x07, the SmartPanel restart on the CLU's return) was already handled by the owner rules as a protocol reset
// of model and link (A-113: no chip restart), here counted; its log line waits for a quiet line (Z-838).
void after_frame(Rt &rt, const link::Outcome &o, uint8_t address_before)
{
  ++rt.stats.counters.frames_received;
  rt.last_frame_ms = now_ms();
  const uint8_t addr = rt.link.last_frame().addr();
  if (addr == link::kBroadcast || addr == address_before)
  {
    ++rt.stats.counters.frames_for_us;
  }
  if (o.reset_request)
  {
    ++rt.stats.counters.resets;
    rt.pending_logs |= kLogReset;
  }
}

// Bytes received after position `i` of a chunk of `got` with `left` still to read; at the chunk's end the driver's
// ring is asked (a late task finds the CLU's replay or next frame there).
std::size_t bytes_after(std::size_t i, std::size_t got, std::size_t left)
{
  const std::size_t after = got - i - 1 + left;
  return after != 0 ? after : uart_buffered();
}

// Feeds the bytes of one data event; bytes inside the receive blanking window of an own transmission are dropped.
// A frame completed while more bytes already wait is stale (A-119 extension, Z-837): the link drops it unanswered.
// Every buffered byte is read, not only the event's size (Z-839): a data event lost or merged by the driver leaves no
// byte behind until the next event; bounded by the ring size per call, so a busy line cannot keep the task here.
void on_data(Rt &rt, std::size_t size)
{
  uint8_t buf[cfg::kTfbusReadChunk];
  const std::size_t buffered = uart_buffered();
  std::size_t left = size > buffered ? size : buffered;
  std::size_t budget = static_cast<std::size_t>(cfg::kTfbusUartRxBytes);
  while (left != 0 && budget != 0)
  {
    const std::size_t want = left < cfg::kTfbusReadChunk ? left : cfg::kTfbusReadChunk;
    const std::size_t got = uart_read(buf, want < budget ? want : budget);
    if (got == 0)
    {
      break;
    }
    budget -= got;
    left -= got;
    if (left == 0)
    {
      left = uart_buffered();
    }
    if (rt.guard.rx_blanked(rt.event_us))
    {
      continue;
    }
    rt.reason = guard::Reason::Reply;
    for (std::size_t i = 0; i < got; ++i)
    {
      const uint8_t before = rt.link.address();
      const bool stale = guard::request_is_stale(bytes_after(i, got, left));
      const link::Outcome o = rt.owner.on_byte(buf[i], now_ms(), stale);
      rt.stats.counters.stale_requests += o.stale ? 1u : 0u;
      if (o.frame)
      {
        after_frame(rt, o, before);
      }
    }
  }
  const uint32_t xor_errors = rt.link.xor_errors();
  if (xor_errors != rt.stats.counters.xor_errors)
  {
    rt.stats.counters.xor_errors = xor_errors;
    rt.xor_rise_ms = now_ms();
  }
}

// One UART event: data into the link, line errors counted, an overflow counted and the input dropped (the driver
// asks for that).  The event queue is reset only without the wake set: a member reset leaves its handles in the set,
// which then overflows and asserts in the UART ISR (A6-01); the events still queued find no bytes and do nothing.
void on_event(Rt &rt, const uart_event_t &ev)
{
  switch (ev.type)
  {
  case UART_DATA:
    on_data(rt, ev.size);
    break;
  case UART_FRAME_ERR:
  case UART_PARITY_ERR:
  case UART_BREAK:
    ++rt.stats.counters.line_errors;
    break;
  case UART_FIFO_OVF:
  case UART_BUFFER_FULL:
    ++rt.stats.counters.fifo_overflows;
    rt.stats.counters.uart_errors += uart_flush_input() ? 0u : 1u;
    if (s_set == nullptr)
    {
      xQueueReset(s_events);
    }
    break;
  default:
    break;
  }
}

// Milliseconds until the next deadline of the task: the link's and the model's, and a pending SmartPanel snapshot
// fill.
uint32_t ms_to_next(Rt &rt, uint32_t now)
{
  uint32_t next = rt.owner.ms_to_next_poll(now);
  if constexpr (kModels.smartpanel)
  {
    const uint32_t fill = sp_host::screen_ms_to_next(now);
    next = fill < next ? fill : next;
  }
  return next;
}

// One UART event within `ticks`: through the queue set, a wake of wake_task() ends the wait without an event (its
// semaphore taken, pdFALSE); a set entry whose event is gone (queue reset after an overflow) is no event either.
// Without the set the event queue alone.
BaseType_t receive_event(uart_event_t &ev, TickType_t ticks)
{
  if (s_set == nullptr)
  {
    return xQueueReceive(s_events, &ev, ticks);
  }
  const QueueSetMemberHandle_t member = xQueueSelectFromSet(s_set, ticks);
  if (member == nullptr)
  {
    return pdFALSE;
  }
  if (member != static_cast<QueueSetMemberHandle_t>(s_events))
  {
    (void)xSemaphoreTake(static_cast<SemaphoreHandle_t>(member), 0);
    return pdFALSE;
  }
  return xQueueReceive(s_events, &ev, 0);
}

// Waits for one event until the next deadline (at most cfg::kTfbusEventWaitMs) and handles it (a wake of
// wake_task() only ends the wait).  The busy time of the pass before the wait is recorded, and an event that was
// already queued is dated back to that pass's start (Z-838), so the reply window and the latency include the time
// the task was busy elsewhere.
void wait_event(Rt &rt)
{
  supervisor::mark(supervisor::Task::Tfbus, supervisor::Stage::TfbusIdle);
  const uint32_t next = status::wait_ms(ms_to_next(rt, now_ms()), cfg::kTfbusEventWaitMs);
  // A run of zero waits ends with one tick, so lower-priority tasks always get the core (cfg::kTfbusZeroWaitLimit).
  const uint32_t wait = status::limit_zero_waits(next, rt.zero_waits, cfg::kTfbusZeroWaitLimit);
  const uint64_t pass_start = rt.loop_start_us;
  const bool was_waiting = uxQueueMessagesWaiting(s_events) > 0;
  rt.stats.loop_busy.add(static_cast<uint32_t>(now_us() - pass_start));
  uart_event_t ev{};
  const BaseType_t got = receive_event(ev, pdMS_TO_TICKS(wait));
  const uint64_t dequeue_us = now_us();
  rt.loop_start_us = dequeue_us;
  if (got != pdTRUE)
  {
    return;
  }
  rt.event_us = guard::arrival_upper_bound(dequeue_us, pass_start, was_waiting);
  supervisor::mark(supervisor::Task::Tfbus, supervisor::Stage::TfbusRx);
  on_event(rt, ev);
}

// The deadlines: the SmartPanel screen's touch input into the model first, then the link's (IO8 address loss,
// SmartPanel receive reset, due SEEK reply sent as a SeekReply; skipped while the model's main loop is blocked,
// Z-820), then the model's timers (its DistributedLogic frames sent as DlBroadcast).
void poll_deadlines(Rt &rt)
{
  if constexpr (kModels.smartpanel)
  {
    sp_host::screen_input();
  }
  const uint32_t now = now_ms();
  rt.reason = guard::Reason::SeekReply;
  (void)rt.owner.poll_link(now);
  rt.reason = guard::Reason::DlBroadcast;
  rt.owner.poll_model(now, rt.sink);
  watch_address(rt);
}

// A new SmartPanel flash copy goes into the store's slot for the app loop (A-118); asked only while the slot is
// free, so the model keeps the image due until it can be handed over (it compares with its stored copy).
void hand_over_copy(Rt &rt)
{
  if constexpr (kModels.smartpanel)
  {
    uint8_t *slot = rt.type != nullptr ? store::slot() : nullptr;
    if (slot != nullptr && sp_host::take_flash_copy(slot))
    {
      store::post();
    }
  }
}

// The snapshot of the task state for the web.
void publish_status(Rt &rt, uint32_t now)
{
  status::Snapshot s;
  s.uart = rt.uart;
  s.module = s_params.module;
  s.serial = s_params.serial;
  s.baud = s_params.baud;
  if constexpr (kModels.smartpanel)
  {
    if (rt.type != nullptr)
    {
      sp_host::fill_status(s.sp);
    }
    s.sp.screen_no_snapshot = sp_host::screen_no_snapshot(now);
  }
  if (s.sp.no_clu != rt.no_clu)
  {
    rt.no_clu = s.sp.no_clu;
    rt.pending_logs |= rt.no_clu ? kLogNoClu : kLogCluBack;
  }
  s.mode = status::mode_of(rt.transmit, rt.link.address(), s.sp.no_clu);
  s.address = rt.link.address();
  s.contact_age_ms = rt.link.ms_since_contact(now);
  s.address_losses = rt.address_losses;
  s.counters = rt.stats.counters;
  s.latency = rt.stats.latency.summary();
  s.loop_busy_max_us = rt.stats.loop_busy.max_us();
  s.tripped = rt.guard.tripped();
  s.last_tx_us = rt.guard.last_tx_us();
  const link::Frame &f = rt.link.last_frame();
  s.last_frame_len = f.len;
  std::memcpy(s.last_frame, f.bytes.data(), f.len);
  s.last_frame_ms = rt.last_frame_ms;
  s.xor_rise_ms = rt.xor_rise_ms;
  rt.rises.update(s.counters, now);
  s.rises = rt.rises.rises();
  s.copy = store::state();
  s.taken_ms = now;
  publish(s);
}

// A posted guard reset (POST /api/tfbus/reset_guard): the trip cleared, the transmit lines back on the UART.
void take_reset(Rt &rt)
{
  if (!take_guard_reset() || !rt.guard.tripped())
  {
    return;
  }
  rt.guard.clear_trip();
  rt.trip_logged = false;
  esp_err_t err = ESP_OK;
  if (rt.transmit)
  {
    err = uart_restore_transmit();
  }
  LOGI(kTag, "transmit guard cleared by request (%s)", esp_err_to_name(err));
}

// A posted change of the SmartPanel sensor values (settings saved): the new values to the model, which samples them
// like its ADC results (A-116).  Without a settings copy (no SmartPanel model) the change is dropped.
void take_sensor_values(Rt &rt)
{
  if constexpr (kModels.smartpanel)
  {
    if (!take_sensor_change() || rt.cfg == nullptr)
    {
      return;
    }
    config_store::get_into(*rt.cfg);
    sp_host::set_operator_values(rt.cfg->tfbus_temp_c, rt.cfg->tfbus_light);
    LOGI(kTag, "SmartPanel sensor values: temperature %d, light %u (0.1 units)", rt.cfg->tfbus_temp_c,
         static_cast<unsigned>(rt.cfg->tfbus_light));
  }
}

// One waiting log line (lowest PendingLog bit) when the line is quiet: no byte in the UART ring and no event queued,
// so no reply can be due while the log call may block (Z-838).  At most one per loop pass.
void emit_pending_log(Rt &rt)
{
  if (rt.pending_logs == 0 || uart_buffered() != 0 || uxQueueMessagesWaiting(s_events) != 0)
  {
    return;
  }
  const uint8_t bit = static_cast<uint8_t>(rt.pending_logs & (0u - rt.pending_logs));
  rt.pending_logs = static_cast<uint8_t>(rt.pending_logs & ~bit);
  switch (bit)
  {
  case kLogAddressed:
    LOGI(kTag, "addressed: idx %u", static_cast<unsigned>(rt.log_addressed));
    break;
  case kLogAddressLost:
    LOGW(kTag, "address %u lost", static_cast<unsigned>(rt.log_lost));
    break;
  case kLogReset:
    LOGI(kTag, "reset: module back to its power-on state");
    break;
  case kLogNoClu:
    LOGW(kTag, "NO CLU: no CLU contact for more than 5 s, module defaults and flash copy");
    break;
  default:
    LOGI(kTag, "CLU back: module restarted (protocol reset)");
    break;
  }
}

// Periodic work after each wake-up: a guard reset request, a sensor-value change, the SmartPanel screen's snapshot
// (after every reply of this wake was sent) and the status snapshot when due.
void housekeeping(Rt &rt)
{
  take_reset(rt);
  take_sensor_values(rt);
  const uint32_t now = now_ms();
  if constexpr (kModels.smartpanel)
  {
    sp_host::screen_publish(now);
  }
  if (ms_clock::reached(now, rt.next_publish_ms))
  {
    rt.next_publish_ms = now + cfg::kTfbusPublishMs;
    publish_status(rt, now);
  }
}

// Joins the UART event queue to `set`: it must be empty to join, and an ISR event may arrive between the reset and the
// add, so up to cfg::kTfbusWakeSetTries tries (A6-08).  An event dropped by the reset only delays its bytes to the
// next event, which reads every buffered byte (on_data).  Returns true when joined.
bool add_events_to_set(QueueSetHandle_t set)
{
  for (int i = 0; i < cfg::kTfbusWakeSetTries; ++i)
  {
    xQueueReset(s_events);
    if (xQueueAddToSet(s_events, set) == pdPASS)
    {
      return true;
    }
  }
  return false;
}

// The wake semaphore and the queue set of the event wait (Z-839).  Set length: every UART event plus the one wake.
// On a failure both are freed and the task waits on the event queue alone (logged; wakes then wait for the next
// event or the time-out).
void open_wake_set()
{
  const SemaphoreHandle_t wake = xSemaphoreCreateBinary();
  QueueSetHandle_t set = xQueueCreateSet(static_cast<UBaseType_t>(cfg::kTfbusUartEvents + 1));
  bool set_free = set != nullptr; // false while the event queue stays a member (deleting the set would dangle)
  if (wake != nullptr && set != nullptr && add_events_to_set(set))
  {
    if (xQueueAddToSet(wake, set) == pdPASS)
    {
      s_set = set;
      s_wake.store(wake, std::memory_order_release);
      return;
    }
    set_free = xQueueRemoveFromSet(s_events, set) == pdPASS;
  }
  if (wake != nullptr)
  {
    vSemaphoreDelete(wake);
  }
  if (set_free)
  {
    vQueueDelete(set);
  }
  LOGE(kTag, "wake set not made: touch input waits for the next UART event (up to %u ms)",
       static_cast<unsigned>(cfg::kTfbusEventWaitMs));
}

// Opens the UART and logs the result; the state for the snapshot.
void open_uart(Rt &rt)
{
  const char *step = "";
  const esp_err_t err = uart_open(s_params.baud, rt.transmit, s_events, step);
  if (err != ESP_OK)
  {
    LOGE(kTag, "UART%u not started (%s: %s)", static_cast<unsigned>(board::kSpec.tfbus.uart), step,
         esp_err_to_name(err));
    rt.uart = status::UartState::Failed;
  }
  else
  {
    rt.uart = status::UartState::Up;
    open_wake_set();
    LOGI(kTag, "UART%u up: RX %u, TX %u, DE %u, %u baud, %s, %s", static_cast<unsigned>(board::kSpec.tfbus.uart),
         static_cast<unsigned>(board::kSpec.tfbus.rx), static_cast<unsigned>(board::kSpec.tfbus.tx),
         static_cast<unsigned>(board::kSpec.tfbus.de), static_cast<unsigned>(s_params.baud),
         status::module_name(s_params.module), rt.transmit ? "transmit" : "listen only");
  }
}

// Task body: the UART on this core (its interrupt follows), then the event loop; a failed install or a model without
// memory leaves the task fed and idle (the line stays held receive-only), reported once.
void task(void *)
{
  supervisor::register_task(supervisor::Task::Tfbus);
  Rt &rt = *s_rt;
  if (rt.uart != status::UartState::NoMemory)
  {
    open_uart(rt);
  }
  rt.loop_start_us = now_us();
  while (true)
  {
    supervisor::feed(supervisor::Task::Tfbus);
    if (s_events == nullptr)
    {
      supervisor::mark(supervisor::Task::Tfbus, supervisor::Stage::TfbusIdle);
      housekeeping(rt);
      vTaskDelay(pdMS_TO_TICKS(cfg::kTfbusEventWaitMs));
      continue;
    }
    wait_event(rt);
    poll_deadlines(rt);
    hand_over_copy(rt);
    housekeeping(rt);
    emit_pending_log(rt);
  }
}

} // namespace

// Gives the wake semaphore (a second give before the take is merged), never waiting.
void wake_task()
{
  const SemaphoreHandle_t wake = s_wake.load(std::memory_order_acquire);
  if (wake != nullptr)
  {
    (void)xSemaphoreGive(wake);
  }
}

// The type model of a transmitting type (the SmartPanel model, created in PSRAM at its power-on with the flash copy
// read from NVS once, A-118); nullptr for a listen-only type and when the model got no memory (`no_memory` set
// then).  Without memory for the store slot the model starts without a stored copy and never hands one over.
link::TypeModel *create_model(const Params &params, bool transmit, bool &no_memory)
{
  no_memory = false;
  link::TypeModel *m = nullptr;
  if constexpr (kModels.smartpanel)
  {
    if (transmit && params.module == settings::TfbusModule::SmartPanel)
    {
      const uint8_t *stored = nullptr;
      if (store::init(sp_host::kCopyBytes) && store::read() == status::CopyRead::Stored)
      {
        stored = store::slot_bytes();
      }
      m = sp_host::create(stored, now_ms());
      no_memory = m == nullptr;
      sp_host::set_operator_values(params.temp_c, params.light);
    }
  }
  return m;
}

// The type model, the state block in PSRAM (the task path reads it through the cache; no DMA or ISR touches it), then
// the task, and the SmartPanel screen hand-off.  A model without memory leaves the type listen-only with the UART off
// (NoMemory).
bool task_start(const Params &params)
{
  s_params = params;
  guard::Config g;
  g.baud = params.baud;
  g.reply_window_us = cfg::kTfbusReplyWindowUs;
  g.trip_margin_us = cfg::kTfbusGuardMarginUs;
  g.transmit = status::transmits(params.module, kModels);
  bool no_memory = false;
  link::TypeModel *model = create_model(params, g.transmit, no_memory);
  if (no_memory)
  {
    g.transmit = false;
  }
  if constexpr (kModels.smartpanel)
  {
    sp_host::screen_init(params.module == settings::TfbusModule::SmartPanel, now_ms());
  }
  void *mem = psram::allocate(sizeof(Rt), "tfbus", kTag);
  if (mem == nullptr)
  {
    LOGE(kTag, "task state alloc failed (%u B)", static_cast<unsigned>(sizeof(Rt)));
    note_start_error(status::StartError::NoMemory);
    return false;
  }
  s_rt = new (mem) Rt(params, g, model);
  if (no_memory)
  {
    s_rt->uart = status::UartState::NoMemory;
  }
  if (model != nullptr)
  {
    s_rt->cfg = static_cast<settings::Settings *>(psram::allocate(sizeof(settings::Settings), "tfbus cfg", kTag));
    if (s_rt->cfg == nullptr)
    {
      LOGE(kTag, "settings copy alloc failed: sensor value changes apply after a restart");
    }
  }
  return task_start::start(cfg::kTaskTfbus, task, nullptr, nullptr);
}

} // namespace tfbus::internal
