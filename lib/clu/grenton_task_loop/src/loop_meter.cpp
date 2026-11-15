// Loop diagnostics of the grenton task (see loop_meter.h, Z-104).  Pure logic, tested natively
// (test_grenton_task_loop).

#include "loop_meter.h"

#include <cstddef>

namespace grenton::task_loop
{

// API names of the steps.
const char *loop_step_name(LoopStep s)
{
  static constexpr const char *kNames[] = {"configs",  "devices",      "discovery", "set_clu_ip", "tftp_socket",
                                           "drain",    "config_json",  "telnet",    "watchdog_log", "port_io",
                                           "gate",     "lua_panel",    "client_reports", "persist", "tftp_tick",
                                           "logs",     "publish",      "sleep"};
  static_assert(sizeof kNames / sizeof kNames[0] == static_cast<std::size_t>(LoopStep::Count), "loop step names");
  const auto i = static_cast<std::size_t>(s);
  return i < static_cast<std::size_t>(LoopStep::Count) ? kNames[i] : "?";
}

// Most passes; the first cause wins a tie.
DelayCause top_cause(const LoopReport &r)
{
  std::size_t best = 0;
  for (std::size_t i = 1; i < static_cast<std::size_t>(DelayCause::Count); ++i)
  {
    if (r.cause_passes[i] > r.cause_passes[best])
    {
      best = i;
    }
  }
  return static_cast<DelayCause>(best);
}

// Most microseconds without the sleep; the first step wins a tie.
LoopStep top_step(const LoopReport &r)
{
  std::size_t best = 0;
  for (std::size_t i = 1; i < static_cast<std::size_t>(LoopStep::Sleep); ++i)
  {
    if (r.step_us[i] > r.step_us[best])
    {
      best = i;
    }
  }
  return static_cast<LoopStep>(best);
}

// Saturating add of a step time.
void LoopMeter::step(LoopStep s, std::uint32_t us)
{
  const auto i = static_cast<std::size_t>(s);
  if (i >= static_cast<std::size_t>(LoopStep::Count))
  {
    return;
  }
  std::uint32_t &v = cur_.step_us[i];
  v = UINT32_MAX - v < us ? UINT32_MAX : v + us;
}

// One pass: its cause, chosen delay, early end of the wait and the skipped wait.
void LoopMeter::pass(DelayCause cause, std::uint32_t chosen_ms, std::uint32_t waited_ms, bool more_waiting)
{
  cur_.passes += 1;
  cur_.chosen_ms += chosen_ms;
  const auto i = static_cast<std::size_t>(cause);
  if (i < static_cast<std::size_t>(DelayCause::Count))
  {
    cur_.cause_passes[i] += 1;
  }
  if (more_waiting)
  {
    cur_.more_waiting += 1;
  }
  else if (waited_ms + 2 <= chosen_ms)
  {
    cur_.early_wakes += 1;
  }
}

// Window roll: start on the first call, hand out and restart after `window_ms`.
bool LoopMeter::roll(std::uint32_t now_ms, std::uint32_t window_ms, LoopReport &out)
{
  if (!started_)
  {
    started_ = true;
    start_ms_ = now_ms;
    cur_ = LoopReport{};
    return false;
  }
  const std::uint32_t elapsed = now_ms - start_ms_;
  if (elapsed < window_ms)
  {
    return false;
  }
  out = cur_;
  out.valid = true;
  out.window_ms = elapsed;
  cur_ = LoopReport{};
  start_ms_ = now_ms;
  return true;
}

} // namespace grenton::task_loop
