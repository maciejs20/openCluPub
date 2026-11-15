#pragma once

// Decisions of the SmartPanel screen hand-off of the tfbus image (docs/tfbus-spec.md §5.1) besides the double buffer
// (tfbus_snap_seq.h): when the tfbus task fills a new snapshot (SnapPacer) and why the screen falls back to the service
// UI (ScreenFault, with its Polish text for the diagnostics screen and /health/ready).
//
// Threads: SnapPacer on the tfbus task only; screen_fault() and screen_fault_text() anywhere (no state).

#include <cstdint>

namespace tfbus::handoff
{

// Paces the snapshot fills of the tfbus task: every wake may have changed the model, a fill runs at most every
// `min_ms`, and a wake inside that interval leaves one fill pending, due when the interval ends (the task's wait
// includes it), so the last change always reaches the screen without a fill on every wake.
class SnapPacer
{
public:
  // No fill sooner than `min_ms` after the previous one.
  explicit SnapPacer(uint32_t min_ms) noexcept : min_ms_(min_ms) {}

  // A wake at now_ms: true when the fill runs now (the first wake, or the interval ended); else one fill is pending.
  bool on_wake(uint32_t now_ms) noexcept;

  // Milliseconds from now_ms until the pending fill is due (0: now), kNone when no fill is pending.
  uint32_t ms_to_fill(uint32_t now_ms) const noexcept;

  // ms_to_fill() when nothing is pending.
  static constexpr uint32_t kNone = UINT32_MAX;

private:
  uint32_t min_ms_;
  uint32_t last_ms_ = 0;
  bool filled_ = false;
  bool pending_ = false;
};

// Why the SmartPanel screen is not shown (the service UI instead).
enum class ScreenFault : uint8_t
{
  None,        // the screen shows the model
  OtherType,   // the configured TF-Bus module type is not the SmartPanel (no model; not a failure)
  NoModel,     // no model: it got no memory, or the tfbus module did not start (crash escalation, settings)
  UartFailed,  // the TF-Bus UART did not start
  NoSnapshot,  // the tfbus task published no snapshot within the time-out after start
};

// The inputs of the fallback decision.
struct ScreenState
{
  bool smartpanel_type = false;  // the configured type is SmartPanel
  bool model = false;            // the model exists (created at the start of the tfbus module)
  bool uart_failed = false;      // the UART install failed
  bool published = false;        // a snapshot was published since start
  uint32_t since_start_ms = 0;   // time since the start of the tfbus module
};

// The fault of `s`: the type first (another type has no screen), then the model, the UART, then a snapshot missing
// once `timeout_ms` passed (before that the screen waits for the first one).
ScreenFault screen_fault(const ScreenState &s, uint32_t timeout_ms) noexcept;

// Polish text of `f` for the diagnostics screen and /health/ready; nullptr for None.
const char *screen_fault_text(ScreenFault f) noexcept;

} // namespace tfbus::handoff
