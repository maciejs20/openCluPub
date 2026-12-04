// Pause of the CLU emulation for the full hardware test (Z-1016, op. 2026-12-04): while paused the grenton task only
// feeds its watchdog, throws away the Grenton UDP datagrams that arrive (no UDP frame from the pause runs after it),
// drains the port-input and port-value queues keeping only the latest value per port (no input edge is replayed) and
// sleeps.  At the resume each port whose latest value differs from the one Lua last saw reaches Lua once, as a value
// change.  The project, the sockets and the engine state stay as they are, so the emulation goes on where it
// stopped.  Object Manager sees the CLU unavailable for that time.  Requests from any task, the pass on the grenton
// task.

#include "grenton/grenton.h"

#include <Arduino.h>
#include <sys/socket.h>

#include <atomic>
#include <cstdint>

#include "app/app_config.h"
#include "core/log.h"
#include "core/supervisor.h"
#include "grenton/internal/runtime.h"
#include "grenton/script/script.h"

namespace grenton
{

namespace
{

constexpr const char *kTag = "clu";

// Written by the requester (app task, hwtest), read by the grenton task.  SRAM atomics.
std::atomic<bool> s_pause_requested{false};
// Written by the grenton task, read by the requester: true while the task stands in the pause.
std::atomic<bool> s_paused{false};

// Reads and drops every datagram waiting on `fd` (non-blocking); at most cfg::kGrentonPauseDropMax per pass.
void drop_datagrams(int fd)
{
  if (fd < 0)
  {
    return;
  }
  std::uint8_t sink[16];
  for (std::uint16_t i = 0; i < cfg::kGrentonPauseDropMax; ++i)
  {
    if (recv(fd, sink, sizeof sink, MSG_DONTWAIT) < 0)
    {
      return;
    }
  }
}

} // namespace

// See grenton.h.
void set_paused(bool paused)
{
  s_pause_requested.store(paused);
}

// See grenton.h.
bool paused()
{
  return s_paused.load();
}

namespace internal
{

// See runtime.h.
bool pause_active()
{
  return s_pause_requested.load() || s_paused.load();
}

// See runtime.h.
bool pause_step()
{
  if (!s_pause_requested.load())
  {
    if (s_paused.exchange(false))
    {
      if constexpr (kModuleObjects)
      {
        resume_module_io();
      }
      LOGI(kTag, "emulation resumed");
    }
    return false;
  }
  if (!s_paused.exchange(true))
  {
    LOGI(kTag, "emulation paused (hardware test)");
  }
  supervisor::feed(supervisor::Task::Grenton);
  supervisor::mark(supervisor::Task::Grenton, supervisor::Stage::GrentonNet);
  drop_datagrams(runtime().udp_fd);
  if constexpr (kModuleObjects)
  {
    pause_module_io();
  }
  vTaskDelay(pdMS_TO_TICKS(cfg::kGrentonPausePollMs));
  return true;
}

} // namespace internal

} // namespace grenton
