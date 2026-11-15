#pragma once

// Loop diagnostics of the grenton task (Z-104: idle load 6 % in some boots, 59–71 % in others): per window of
// cfg::kGrentonLoopStatsWindowMs the passes, the sleep the loop chose and which input decided it
// (task_loop::DelayCause), how often the wait ended early (a socket woke it) or was skipped (more datagrams waiting),
// and the microseconds spent in each step of a pass.  Pure counters; written by the grenton task only, the finished
// window is copied out (the firmware publishes it under its status lock).

#include <cstdint>

#include "task_loop.h"

namespace grenton::task_loop
{

// Steps of one loop pass (groups of the step_* calls of src/grenton/task.cpp loop_pass), in pass order.
enum class LoopStep : std::uint8_t
{
  Configs = 0,   // settings and time configuration
  Devices,       // module list update, element names, operator requests, IP note
  Discovery,     // discovery, refresh_modules and refresh_config sends
  SetCluIp,      // req_set_clu_ip bind
  TftpSocket,    // TFTP socket open / close
  Drain,         // UDP, TFTP and TCP receive (req: frames run Lua here)
  ConfigJson,    // CONFIG.JSON regeneration
  Telnet,        // telnet 23 / 24
  WatchdogLog,   // a:\WATCHDOG.LOG
  PortIo,        // port input, module outputs, port values, SmartPanel input
  Gate,          // GATE Modbus
  LuaPanel,      // Lua timers and events, SmartPanel
  ClientReports, // client reports
  Persist,       // Storage snapshot and object settings
  TftpTick,      // TFTP timer and window
  Logs,          // socket report and the once-logs
  Publish,       // status publication
  Sleep,         // the loop delay itself (select or vTaskDelay)
  Count,
};

// API name of a step ("configs", "devices", ..., "sleep"); "?" out of range.
const char *loop_step_name(LoopStep s);

// One finished window.
struct LoopReport
{
  bool valid = false;            // a full window was measured
  std::uint32_t window_ms = 0;   // its length
  std::uint32_t passes = 0;      // loop passes
  std::uint32_t chosen_ms = 0;   // sum of the delays the loop chose
  std::uint32_t early_wakes = 0; // passes whose wait ended at least 2 ms before the chosen delay
  std::uint32_t more_waiting = 0; // passes that skipped the socket wait (more datagrams waiting)
  std::uint32_t cause_passes[static_cast<std::uint8_t>(DelayCause::Count)] = {};
  std::uint32_t step_us[static_cast<std::uint8_t>(LoopStep::Count)] = {};
};

// The input that decided the most passes of `r` (Max when there were none).
DelayCause top_cause(const LoopReport &r);
// The step with the most microseconds of `r`, the sleep not counted (Configs when all are 0).
LoopStep top_step(const LoopReport &r);

// Counter of the running window.
class LoopMeter
{
public:
  // Adds `us` microseconds to step `s` of the running window.
  void step(LoopStep s, std::uint32_t us);
  // Ends one pass: the delay chosen (`chosen_ms`, decided by `cause`), the time it really waited (`waited_ms`) and
  // whether the socket wait was skipped (`more_waiting`).
  void pass(DelayCause cause, std::uint32_t chosen_ms, std::uint32_t waited_ms, bool more_waiting);
  // At `now_ms`: the first call starts the window; once `window_ms` passed the finished window goes to `out`, a new
  // one starts and true is returned; otherwise false and `out` is unchanged.  Wrap-safe.
  bool roll(std::uint32_t now_ms, std::uint32_t window_ms, LoopReport &out);

private:
  LoopReport cur_{};
  std::uint32_t start_ms_ = 0;
  bool started_ = false;
};

} // namespace grenton::task_loop
