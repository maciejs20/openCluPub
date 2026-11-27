// Status of the TF-Bus module for the web (tfbus.h fill_status, fill_summary, reset_guard, fault; internal.h publish,
// take_guard_reset): a double buffer of the task's snapshot (spec §5.2 "Status for the web").  The tfbus task writes
// the half the readers do not use and then advances the sequence number; a reader copies the half the number names
// and keeps the copy only when the number did not move meanwhile, so httpd never waits for the tfbus task and never
// takes a lock of it (review #20).
//
// The two halves are one PSRAM block allocated at the first publish; the sequence number and the request flags are
// SRAM atomics (RMW only in SRAM, CLAUDE.md §2).

#include "tfbus/tfbus.h"

#include <esp_timer.h>

#include <atomic>
#include <cstdio>
#include <new>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "tfbus/internal.h"
#include "tfbus/smartpanel/sp_host.h"
#include "core/uptime.h"

namespace tfbus
{

namespace
{

constexpr const char *kTag = "tfbus";

// The two halves (PSRAM, allocated once by the writer before its first publish; never freed).
std::atomic<status::Snapshot *> s_halves{nullptr};
// Number of publishes; half (seq & 1) holds the newest snapshot, 0 = none yet.
std::atomic<uint32_t> s_seq{0};
// POST /api/tfbus/reset_guard posted (httpd sets, the tfbus task takes it).
std::atomic<bool> s_guard_reset{false};
// Latest guard and UART state for reset_guard() and fault() without a copy.
std::atomic<bool> s_tripped{false};
std::atomic<uint8_t> s_uart{static_cast<uint8_t>(status::UartState::Starting)};
// Anomaly bits of the last published snapshot (fault model input).  Writer: tfbus task; readers: any.  SRAM.
std::atomic<uint16_t> s_anomalies{0};
// Why no snapshot was ever published (status::StartError; Z-864, audit A6-02): set once, first cause wins.  SRAM.
std::atomic<uint8_t> s_start_error{static_cast<uint8_t>(status::StartError::None)};

// The recorded start error.
status::StartError start_error()
{
  return static_cast<status::StartError>(s_start_error.load(std::memory_order_relaxed));
}

// The object of a module without a snapshot: the start error when one was recorded, otherwise "starting".
void fill_without_snapshot(JsonObject out)
{
  const status::StartError e = start_error();
  if (e != status::StartError::None)
  {
    status::not_started_json(e, out);
    return;
  }
  out["uart"] = status::uart_name(status::UartState::Starting);
}

// The dashboard limits of app_config.h.
status::Limits limits()
{
  status::Limits l;
  l.clu_silence_ms = cfg::kTfbusCluSilenceMs;
  l.xor_rising_ms = cfg::kTfbusXorRisingMs;
  l.latency_us = cfg::kTfbusLatencyLimitUs;
  l.rise_window_ms = cfg::kTfbusAnomalyWindowMs;
  return l;
}

// Copies the newest snapshot into `out`; false before the first publish or when the writer kept moving.
bool read(status::Snapshot &out)
{
  status::Snapshot *halves = s_halves.load(std::memory_order_acquire);
  for (int i = 0; i < cfg::kTfbusStatusReadTries && halves != nullptr; ++i)
  {
    const uint32_t before = s_seq.load(std::memory_order_acquire);
    if (before == 0)
    {
      return false;
    }
    out = halves[before & 1u];
    std::atomic_thread_fence(std::memory_order_acquire);
    if (s_seq.load(std::memory_order_relaxed) == before)
    {
      return true;
    }
  }
  return false;
}

} // namespace

namespace internal
{

// Writes the half after the newest, then makes it the newest.  The first call allocates the halves.
void publish(const status::Snapshot &s)
{
  status::Snapshot *halves = s_halves.load(std::memory_order_relaxed);
  if (halves == nullptr)
  {
    void *mem = psram::allocate(2 * sizeof(status::Snapshot), "tfbus status", kTag);
    if (mem == nullptr)
    {
      // Logged once: the next publishes try again silently; the start error makes it visible (A6-02).
      if (start_error() == status::StartError::None)
      {
        LOGE(kTag, "status block alloc failed: the module state is not shown");
      }
      note_start_error(status::StartError::StatusNoMemory);
      return;
    }
    halves = new (mem) status::Snapshot[2];
    s_halves.store(halves, std::memory_order_release);
  }
  const uint32_t next = s_seq.load(std::memory_order_relaxed) + 1;
  halves[next & 1u] = s;
  std::atomic_thread_fence(std::memory_order_release);
  s_seq.store(next, std::memory_order_release);
  s_tripped.store(s.tripped, std::memory_order_relaxed);
  s_uart.store(static_cast<uint8_t>(s.uart), std::memory_order_relaxed);
  s_anomalies.store(status::anomalies(s, limits()), std::memory_order_relaxed);
}

// First cause wins (compare-exchange on the SRAM atomic).
void note_start_error(status::StartError e)
{
  uint8_t none = static_cast<uint8_t>(status::StartError::None);
  s_start_error.compare_exchange_strong(none, static_cast<uint8_t>(e), std::memory_order_relaxed);
}

// One reset request at most per call.
bool take_guard_reset()
{
  return s_guard_reset.exchange(false);
}

// The state stored by the last publish.
status::UartState uart_state()
{
  return static_cast<status::UartState>(s_uart.load(std::memory_order_relaxed));
}

} // namespace internal

// Full status from the stable half; before the first snapshot {"uart":"starting"}, or the start error.
void fill_status(JsonObject out)
{
  status::Snapshot s;
  if (!read(s))
  {
    fill_without_snapshot(out);
    return;
  }
  status::to_json(s, limits(), out);
}

// Summary from the stable half; before the first snapshot {"uart":"starting"}, or the start error.
void fill_summary(JsonObject out)
{
  status::Snapshot s;
  if (!read(s))
  {
    fill_without_snapshot(out);
    return;
  }
  status::summary_json(s, limits(), out);
}

// The text of the stable half; before the first snapshot the start error text, or the "starting" text.
void service_text(char *out, std::size_t cap)
{
  status::Snapshot s;
  const bool valid = read(s);
  const char *start = valid ? nullptr : status::start_error_fault(start_error());
  if (start != nullptr && cap > 0)
  {
    std::snprintf(out, cap, "%s", start);
    return;
  }
  status::service_text(s, valid, out, cap);
}

// Posted only while the guard is tripped.
bool reset_guard()
{
  if (!s_tripped.load(std::memory_order_relaxed))
  {
    return false;
  }
  s_guard_reset.store(true);
  return true;
}

// A start error first, then the UART (nothing works without it), the model memory, the guard, then the SmartPanel
// screen's snapshot.
const char *fault()
{
  // A module that never started (or whose state cannot be shown) first: nothing below is known then (A6-02).
  if (const char *start = status::start_error_fault(start_error()); start != nullptr)
  {
    return start;
  }
  const uint8_t uart = s_uart.load(std::memory_order_relaxed);
  if (uart == static_cast<uint8_t>(status::UartState::Failed))
  {
    return "TF-Bus: UART nie wystartował";
  }
  if (uart == static_cast<uint8_t>(status::UartState::NoMemory))
  {
    return "TF-Bus: brak pamięci na model modułu";
  }
  if (s_tripped.load(std::memory_order_relaxed))
  {
    return "TF-Bus: zadziałało zabezpieczenie nadawania";
  }
  // The SmartPanel screen got no snapshot from the model within its time-out (stage 1d-3).
  if constexpr (internal::kModels.smartpanel && board::kFeatures.smartpanel)
  {
    if (sp_host::screen_no_snapshot(static_cast<uint32_t>(esp_timer_get_time() / uptime::kUsPerMs)))
    {
      return "TF-Bus: model nie podał obrazu ekranu SmartPanel";
    }
  }
  return nullptr;
}

// See tfbus/tfbus.h: the bits stored by the last publish (anomalies() is pure on the snapshot, so they equal the bits
// of /api/status without copying the snapshot onto the caller's stack).
std::uint16_t anomaly_bits()
{
  return s_anomalies.load(std::memory_order_relaxed);
}

// See tfbus/tfbus.h.
bool not_started()
{
  const status::StartError e = start_error();
  return e != status::StartError::None && e != status::StartError::StatusNoMemory;
}

// See tfbus/tfbus.h.
bool status_no_memory()
{
  return start_error() == status::StartError::StatusNoMemory;
}

// See tfbus/tfbus.h: the kind of the fault() reason, checked in the same order.
faults::TfbusFault fault_kind()
{
  if (start_error() != status::StartError::None)
  {
    return faults::TfbusFault::NotStarted;
  }
  const uint8_t uart = s_uart.load(std::memory_order_relaxed);
  if (uart == static_cast<uint8_t>(status::UartState::Failed))
  {
    return faults::TfbusFault::UartFailed;
  }
  if (uart == static_cast<uint8_t>(status::UartState::NoMemory))
  {
    return faults::TfbusFault::NoMemory;
  }
  if (s_tripped.load(std::memory_order_relaxed))
  {
    return faults::TfbusFault::GuardTripped;
  }
  if constexpr (internal::kModels.smartpanel && board::kFeatures.smartpanel)
  {
    if (sp_host::screen_no_snapshot(static_cast<uint32_t>(esp_timer_get_time() / uptime::kUsPerMs)))
    {
      return faults::TfbusFault::ScreenNoSnapshot;
    }
  }
  return faults::TfbusFault::None;
}

} // namespace tfbus
