#pragma once

// Transmit guard of the panel as one TF-Bus module (docs/tfbus-spec.md R-L3, R-L5; deviation A-119, approved by the
// operator 2026-10-23): a pure state machine the transmit path of src/tfbus asks before every frame and tells about
// every transmission.  It is a bus-safety addition the original modules do not have and that never acts in normal
// use:
// - a frame goes out only for an allowed reason: a Reply within the reply window after a complete frame for us (the
//   CLU gives up after 20 ms, spec L13), a SeekReply or a DlBroadcast, and only while transmitting is allowed at all
//   (no type model: listen only);
// - at most 32 bytes per frame (the longest reply the CLU reads, spec L7);
// - a transmission that lasts longer than (len + 1) characters plus the margin trips the guard; the trip is latched:
//   the owner forces DE low, stops the transmitter and sends nothing more until clear_trip() (restart or the
//   authorised POST /api/tfbus/reset_guard);
// - receive blanking (R-L5): received bytes are ignored from the start of a transmission until it is done plus one
//   character, so no own echo reaches the link;
// - a request already followed by received bytes when it is complete is stale (request_is_stale(), Z-837).
//
// Times are µs of a monotonic 64-bit clock (esp_timer_get_time() on the board), so they never wrap.
//
// No heap, plain values.  Not thread-safe: one owner (the `tfbus` task) calls every method.

#include <cstddef>
#include <cstdint>

namespace tfbus::guard
{

// The longest frame the guard lets out (spec L7: 32 B, the CLU's reply limit).
constexpr uint8_t kMaxFrameLen = 32;
// Bits of one UART character at 8N1: start, 8 data, stop.
constexpr uint32_t kBitsPerChar = 10;

// Why a frame is to be sent.
enum class Reason : uint8_t
{
  Reply,       // answer to a request: only within the reply window after a complete frame for us
  SeekReply,   // the delayed SEEK answer (spec §3.2)
  DlBroadcast  // a Distributed Logic F1 broadcast (spec L8)
};

// Answer of may_send().
enum class Verdict : uint8_t
{
  Ok,
  Tripped,       // the guard tripped: nothing goes out until clear_trip()
  ListenOnly,    // transmitting is not allowed in this image (no type model yet)
  BadLength,     // 0 or more than 32 bytes
  Busy,          // a transmission is in progress
  OutsideWindow  // a Reply with no complete frame for us within the reply window
};

// Latched trip state.
enum class Trip : uint8_t
{
  None,
  Overrun  // a transmission lasted longer than its limit
};

// Tuning of one guard: the values come from the owner (src: cfg::kTfbus* in app_config.h and the tfbus_baud
// setting), the library keeps no copy of them.
struct Config
{
  uint32_t baud = 0;             // line rate; 0 is taken as 1
  uint32_t reply_window_us = 0;  // a Reply is allowed while now - frame time <= this
  uint32_t trip_margin_us = 0;   // added to (len + 1) characters
  bool transmit = false;         // false: listen only, every may_send() is ListenOnly
};

// A request frame that was complete while `bytes_after_frame` further received bytes already waited behind it is
// stale (spec R-L3, R-L4; A-119 extension, operator 2026-10-25, Z-837): the CLU has given up on it (its replay or the
// next CLU frame is already on the line), so it is neither applied nor answered; an answer would land in the next
// transaction's window.  True when any byte waits.
bool request_is_stale(std::size_t bytes_after_frame) noexcept;

// Upper bound of a request's arrival for the reply window and the latency (spec R-L4, A-122, Z-838): an event that
// already waited in the queue when the task called xQueueReceive arrived at the latest when the previous loop pass
// started its work (`loop_start_us`, taken as the bound so the window never opens later than the arrival); an event
// the task waited for arrived at its dequeue time `dequeue_us`.
uint64_t arrival_upper_bound(uint64_t dequeue_us, uint64_t loop_start_us, bool was_waiting) noexcept;

// Duration of one character in µs at `baud`, rounded up (115200: 87; 0 baud is taken as 1).
uint32_t char_us(uint32_t baud) noexcept;

// Longest allowed transmission of `len` bytes in µs: (len + 1) characters (rounded up) plus `margin_us`
// (115200, 32 B, 1 ms: 3865).
uint32_t tx_limit_us(uint8_t len, uint32_t baud, uint32_t margin_us) noexcept;

// Bound of the wait for the end of a transmission of `len` bytes in ms: tx_limit_us() rounded up to whole ms plus one
// tick of 1 ms, so the wait never ends before the limit at any line rate (115200, 32 B, 1 ms: 5; 9600, 4 B: 8).
uint32_t tx_wait_ms(uint8_t len, uint32_t baud, uint32_t margin_us) noexcept;

// Whether a Reply's latency goes into the latency statistics for verdict `v`: a reply sent, and one refused because
// the reply window had closed (a late reply is the very case the latency anomaly reports).
bool latency_counts(Reason reason, Verdict v) noexcept;

// How a transmission ended (Guard::end_tx).
struct TxEnd
{
  Trip trip = Trip::None;     // latched trip state after the end
  bool wait_timeout = false;  // the TX done wait failed although the limit was not passed; closed here
};

// The guard of one bus line.
class Guard
{
public:
  // Untripped, idle, no frame for us yet.
  explicit Guard(const Config &config) noexcept;

  // A complete frame for us (own address or broadcast) was received at now_us: the reply window opens.
  void on_request(uint64_t now_us) noexcept;

  // Whether a frame of `len` bytes may go out now for `reason` (first failing rule in the Verdict order).
  Verdict may_send(Reason reason, uint8_t len, uint64_t now_us) const noexcept;

  // The owner started transmitting `len` bytes at now_us (after an Ok verdict).
  void on_tx_start(uint8_t len, uint64_t now_us) noexcept;

  // The transmission ended at now_us.  Returns Trip::Overrun (latched) when it lasted longer than its limit.
  Trip on_tx_done(uint64_t now_us) noexcept;

  // Periodic check while a transmission runs: trips (latched) when it is past its limit at now_us; the
  // transmission then counts as ended at now_us.  Returns the latched state.
  Trip check(uint64_t now_us) noexcept;

  // End of the bounded TX done wait at now_us: `wait_ok` closes the transmission (on_tx_done); a failed wait runs the
  // limit check, and a transmission still open after it is closed too (wait_timeout), so the guard never stays
  // transmitting with every received byte blanked and every send Busy.
  TxEnd end_tx(bool wait_ok, uint64_t now_us) noexcept;

  // True while received bytes must be ignored: from TX start until TX done (or the trip) plus one character.
  bool rx_blanked(uint64_t now_us) const noexcept;

  // Latched trip state and whether a transmission is in progress.
  Trip trip() const noexcept { return trip_; }
  bool tripped() const noexcept { return trip_ != Trip::None; }
  bool transmitting() const noexcept { return transmitting_; }

  // Duration of the last finished transmission in µs (0 before the first).
  uint32_t last_tx_us() const noexcept { return last_tx_us_; }

  // Clears the latched trip (restart or the authorised reset request).  A transmission in progress stays tracked.
  void clear_trip() noexcept { trip_ = Trip::None; }

private:
  // Ends the transmission at now_us: blanking end, duration and the limit check.
  void finish(uint64_t now_us) noexcept;

  Config config_;
  uint32_t char_us_;
  Trip trip_ = Trip::None;
  bool transmitting_ = false;
  bool has_request_ = false;
  bool has_tx_ = false;  // a transmission has started since construction (blanking window valid)
  uint64_t request_us_ = 0;
  uint64_t tx_start_us_ = 0;
  uint64_t blank_end_us_ = 0;
  uint32_t tx_limit_us_ = 0;
  uint32_t last_tx_us_ = 0;
};

}  // namespace tfbus::guard
