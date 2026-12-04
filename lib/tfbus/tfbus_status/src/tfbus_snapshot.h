#pragma once

// Status snapshot of the TF-Bus module (docs/tfbus-spec.md §5.6, docs/api.md GET /api/tfbus): what the tfbus task
// publishes for the web – module, link, counters, latency, guard, last frame – with the dashboard anomalies and the
// JSON of the full status and of the /api/status summary.  The anomaly codes go to the page, which shows the Polish
// texts (web/js/status.js).
//
// Plain value type, no heap.  Threads: built by the tfbus task, copied out of the double buffer of src/tfbus by any
// task; the functions are pure.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

#include "settings_model.h"
#include "tfbus_codes.h"
#include "tfbus_guard.h"
#include "tfbus_io8_status.h"
#include "tfbus_stats.h"

namespace tfbus::status
{

// What the link does on the bus.
enum class Mode : uint8_t
{
  Listen,       // no type model yet: receive only, nothing transmitted
  Unaddressed,  // transmitting allowed, no own address
  Addressed,    // transmitting allowed, own address set
  NoClu         // SmartPanel: the model is in NO CLU (no CLU contact for more than 5 s, `link_poll` 0x8a8a)
};

// State of the TF-Bus UART.
enum class UartState : uint8_t
{
  Starting,  // the task has not installed it yet
  Up,
  Failed,    // the install failed: nothing is received
  NoMemory   // the type model got no memory: the UART is not started, nothing is received
};

// Value of a time field that has no time yet (no contact, no frame).
constexpr uint32_t kNever = UINT32_MAX;

// What the start-up read of the stored SmartPanel flash copy found (A-118: the module's flash rows in NVS).
enum class CopyRead : uint8_t
{
  None,      // nothing stored yet (or the read failed): the model starts without a copy
  Stored,    // a copy of the expected size: passed to the model
  WrongSize  // a blob of another size (another firmware's layout): not used, as if none were stored
};

// The read of `len` bytes (`found`: the key exists and was read) against the model's copy size `expected`.
CopyRead copy_read(bool found, std::size_t len, std::size_t expected) noexcept;

// The SmartPanel model as the snapshot shows it (GET /api/tfbus "smartpanel"; `present` false for another type).
struct SpStatus
{
  bool present = false;           // the configured type is SmartPanel and its model runs
  bool no_clu = false;            // NO CLU (Model::no_clu)
  bool config_received = false;   // all four page types received (`page_set_obj`, g_ui +0xce)
  bool config_wait_over = false;  // the configuration wait of `ui_task` ended (11 x 1000 ms or the configuration)
  uint8_t shown_page = 0;         // page 1..4, 0 when none
  uint8_t page_types[4] = {};     // page type of pages 1..4 (4 = not received yet)
  bool pending_a = false;         // status blocks waiting for STATUS
  bool pending_b = false;
  bool pending_c = false;
  uint8_t output_mask = 0;        // 0x11 / 0x12 outputs (I-35: stored, nothing driven)
  bool main_loop_blocked = false; // the cleaning loop stops the main loop (Z-820)
  // The SmartPanel screen of a display image (stage 1d-3): touch inputs the queue to the model refused (full), and
  // no snapshot reached the screen within its time-out (the service UI is shown instead).
  uint32_t input_dropped = 0;
  bool screen_no_snapshot = false;
};

// The NVS copy store as the snapshot shows it (GET /api/tfbus "flash_copy").
struct CopyStore
{
  bool stored = false;        // a copy of the expected size is in NVS (read at start or written since)
  uint16_t bytes = 0;         // its size (0 when none)
  uint32_t writes = 0;        // copies written since start
  bool write_failed = false;  // the last write failed (dashboard anomaly copy_write_failed)
};

// Clock (ms) of the last rise of each counter the dashboard reports while it keeps rising; kNever before the first.
struct Rises
{
  uint32_t replies_late_ms = kNever;
  uint32_t stale_requests_ms = kNever;
  uint32_t line_errors_ms = kNever;
  uint32_t fifo_overflows_ms = kNever;
};

// Keeps the previous counter values and stamps the clock of every rise (pure; the task clock is passed in).
// Thread: the tfbus task only.
class RiseTracker
{
public:
  // Compares `c` with the values of the previous call and stamps `now_ms` on each counter that changed.
  void update(const stats::Counters &c, uint32_t now_ms) noexcept;

  // The stamps.
  const Rises &rises() const noexcept { return rises_; }

private:
  stats::Counters prev_;
  Rises rises_;
};

// The snapshot.  Times are ms of the task clock; `taken_ms` is the clock when it was built, so ages are relative.
struct Snapshot
{
  UartState uart = UartState::Starting;
  settings::TfbusModule module = settings::TfbusModule::SmartPanel;
  uint32_t serial = 0;
  uint32_t baud = 0;
  Mode mode = Mode::Listen;
  uint8_t address = link::kUnassigned;
  uint32_t contact_age_ms = kNever;  // ms since the last CLU contact at taken_ms (Link::ms_since_contact)
  uint32_t address_losses = 0;       // own address lost (IO8 address loss, RESET) since start
  stats::Counters counters;
  stats::Summary latency;
  uint32_t loop_busy_max_us = 0;  // longest busy pass of the tfbus task loop (stats::LoopBusy, Z-838)
  bool tripped = false;  // transmit guard latched
  uint32_t last_tx_us = 0;
  uint8_t last_frame[link::kFrameCapacity] = {};
  uint8_t last_frame_len = 0;
  uint32_t last_frame_ms = kNever;  // clock of the last complete frame
  uint32_t xor_rise_ms = kNever;    // clock of the last new XOR error
  Rises rises;                      // clocks of the last rise of late replies, stale requests, line errors, overflows
  CopyStore copy;                   // SmartPanel flash copy in NVS (A-118); all false/0 for another type
  SpStatus sp;                      // SmartPanel model state; present false for another type
  Io8Status io8;                    // IO_MODULE_DIN_8 model state; present false for another type
  uint32_t taken_ms = 0;
};

// Limits of the anomalies (src: cfg::kTfbusCluSilenceMs, kTfbusXorRisingMs, kTfbusLatencyLimitUs,
// kTfbusAnomalyWindowMs).
struct Limits
{
  uint32_t clu_silence_ms = 0;  // addressed and no contact for longer: no_clu
  uint32_t xor_rising_ms = 0;   // a new XOR error younger than this: xor_rising
  uint32_t latency_us = 0;      // a reply latency at or above this: latency_high
  uint32_t rise_window_ms = 0;  // a rise of a Rises counter younger than this: its anomaly
};

// Anomaly bits (anomalies()).
constexpr uint32_t kAnomalyUartFailed = 1u << 0;
constexpr uint32_t kAnomalyNoClu = 1u << 1;
constexpr uint32_t kAnomalyAddressLost = 1u << 2;
constexpr uint32_t kAnomalyXorRising = 1u << 3;
constexpr uint32_t kAnomalyGuardTripped = 1u << 4;
constexpr uint32_t kAnomalyLatencyHigh = 1u << 5;
constexpr uint32_t kAnomalyNoMemory = 1u << 6;
constexpr uint32_t kAnomalyCopyWriteFailed = 1u << 7;
constexpr uint32_t kAnomalyConfigMissing = 1u << 8;
constexpr uint32_t kAnomalyInputDropped = 1u << 9;
constexpr uint32_t kAnomalyScreenNoSnapshot = 1u << 10;
constexpr uint32_t kAnomalyUartErrors = 1u << 11;
constexpr uint32_t kAnomalyRepliesLate = 1u << 12;
constexpr uint32_t kAnomalyStaleRequests = 1u << 13;
constexpr uint32_t kAnomalyLineErrors = 1u << 14;
constexpr uint32_t kAnomalyFifoOverflows = 1u << 15;
constexpr uint32_t kAnomalyOutputsFailed = 1u << 16;

// Mode of the link: Listen without transmitting, NoClu while the SmartPanel model is in NO CLU, else Addressed or
// Unaddressed by the own address.
Mode mode_of(bool transmit, uint8_t address, bool no_clu = false) noexcept;

// The anomaly bits of the snapshot (spec §5.6): the UART failed; the type model got no memory; addressed and no CLU
// contact for longer than the limit (or never), or the SmartPanel in NO CLU; the SmartPanel configuration wait ended
// without a configuration from the CLU; the address was lost at least once; a new XOR error within the
// window; the guard tripped; the largest reply latency at or above the limit; the last flash-copy write failed; the
// SmartPanel screen lost a touch input (queue full) or got no snapshot within its time-out; a UART write was refused
// or short, or a flush of the own echo failed; late replies, stale requests, line errors or FIFO overflows rose
// within the rise window; the IO8 outputs could not be written (Io8Status::outputs_failed).
// FORCEASK collisions (broadcast replies) are no anomaly.
uint32_t anomalies(const Snapshot &s, const Limits &limits) noexcept;

// API names: mode ("listen", "unaddressed", "addressed", "no_clu"), UART state ("starting", "up", "failed",
// "no_memory") and anomaly bit ("uart_failed", "no_clu", "address_lost", "xor_rising", "guard_tripped",
// "latency_high", "no_memory", "copy_write_failed", "config_missing", "input_dropped", "screen_no_snapshot",
// "uart_errors", "replies_late", "stale_requests", "line_errors", "fifo_overflows", "outputs_failed"; "?" for
// another value).
const char *mode_name(Mode m) noexcept;
const char *uart_name(UartState u) noexcept;
const char *anomaly_name(uint32_t bit) noexcept;

// Writes the last frame as upper-case hex without separators into `out` (2 × len + 1 bytes, at most 65); "" when
// empty.
void frame_hex(const Snapshot &s, char (&out)[2 * link::kFrameCapacity + 1]) noexcept;

// GET /api/tfbus: module, uart, link, counters, latency_us, loop_busy_max_us, guard, last_frame, flash_copy,
// smartpanel (SmartPanel only), io8 (IO_MODULE_DIN_8 only), anomalies (docs/api.md).
void to_json(const Snapshot &s, const Limits &limits, JsonObject out) noexcept;

// The "tfbus" object of /api/status: type, sn, uart, mode, address, clu_seen_ms, frames, xor_errors,
// broadcast_replies, stale_requests, latency_max_us, loop_busy_max_us, guard_tripped, (SmartPanel only)
// config_received and page, (IO_MODULE_DIN_8 only) din, dout and dl_active, anomalies.
void summary_json(const Snapshot &s, const Limits &limits, JsonObject out) noexcept;

// The lines of the TF-Bus card on the service screen (Polish, '\n' between lines), at most `cap` - 1 characters:
//   "Moduł TF-Bus: <OM name>, SN <sn>"
//   "Adres: <address or "brak">, tryb: <mode in Polish>"
//   SmartPanel only: "Konfiguracja z CLU: otrzymana|brak, strona <page or "żadna">"
// `valid` false (no snapshot yet): "Moduł TF-Bus: uruchamia się".  A UART that is not up replaces the second line
// with "UART: nie działa" (failed) or "UART: brak pamięci na model" (no memory).
void service_text(const Snapshot &s, bool valid, char *out, std::size_t cap) noexcept;

// Why the module never published a snapshot (Z-864, audit A6-02): set by tfbus::start() on each early return and by
// the first publish when the status block got no memory.  None while the start went through.
enum class StartError : uint8_t
{
  None,
  HoldFailed,     // the line could not be held receive-only: no task started
  Disabled,       // the crash escalation left the task out
  NoMemory,       // the settings copy or the task state got no memory
  TaskFailed,     // the task could not be created
  StatusNoMemory  // the task runs, but the status block got no memory: nothing is shown
};

// API name of a start error ("hold_failed", "disabled", "no_memory", "task_failed", "status_no_memory"; "none" for
// None, "?" for another value).
const char *start_error_name(StartError e) noexcept;

// /health/ready reason and attention text of a start error, e.g. "TF-Bus: moduł nie wystartował (brak pamięci)";
// nullptr for None.
const char *start_error_fault(StartError e) noexcept;

// The status object while no snapshot exists and the start failed: {"uart":"not_started","start_error":<name>,
// "anomalies":["not_started"]} (the same keys in /api/tfbus and the "tfbus" object of /api/status).
void not_started_json(StartError e, JsonObject out) noexcept;

}  // namespace tfbus::status
