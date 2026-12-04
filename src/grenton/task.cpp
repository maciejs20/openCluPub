// Grenton task body: UDP/TFTP/TCP protocol handling (the loop sleeps on its sockets, Z-217), the file store, the telnet
// log, the module list, operator requests (reload, forget) and the loop diagnostics; the project itself runs in the
// engine of the board (grenton/engine.h: the Lua engine of src/grenton/script/), which this loop
// calls at fixed points of every pass.  Engine-neutral: this file includes no engine library.  Everything here runs on
// the grenton task.

#include "grenton/internal/runtime.h"

#include <Arduino.h>
#include <esp_mac.h>
#include <esp_timer.h>

#include <cerrno>
#include <ctime>
#include <sys/select.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <new>
#include <optional>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/mem_steps.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/sockets.h"
#include "core/supervisor.h"
#include "core_clock.h"
#include "grenton/clu/files/file_store.h"
#include "grenton/clu/files/user_storage.h"
#include "grenton/engine.h"
#include "grenton/modules/names/element_names.h"
#include "grenton/proto/tcp/tcp.h"
#include "grenton/proto/telnet/telnet_server.h"
#include "grenton/proto/telnet/telnet_shell_server.h"
#include "socket_budget.h"
#include "task_loop.h"
#include "udp_dispatch.h"
#include "tcp_channel.h"
#include "tftp_trace.h"
#include "tftp_window.h"
#include "ms_clock.h"

namespace grenton::internal
{

namespace
{
constexpr const char *kTag = "clu";

// Local time for the telnet log, also before the clock is synchronised (the CLU prints the date of its RTC
// whether it was set or not); false only when the conversion fails.
bool local_time_cb(std::tm &out)
{
  const time_t now = time(nullptr);
  return localtime_r(&now, &out) != nullptr;
}

// Allocates the task workspace with psram::allocate (PSRAM first, internal RAM as a fallback; a
// warning is logged on fallback).  Returns nullptr without memory.
void *alloc_workspace()
{
  return psram::allocate(sizeof(Workspace), "workspace", kTag);
}

} // namespace

// Millisecond clock of the engine and the telnet log (wraps after ~49 days).
std::uint32_t host_now_ms()
{
  return static_cast<std::uint32_t>(millis());
}

// Unix time of openClu, or 0 while the clock is not synchronised.
std::int64_t panel_epoch()
{
  const time_t now = time(nullptr);
  // openClu's clock bound (Z-784, the same in net): an earlier time means the clock was never set.
  if (now < core_clock::kMinValidEpoch)
  {
    return 0;
  }
  return static_cast<std::int64_t>(now);
}

// Peer of a datagram source for the TFTP server (address and port as received, only compared).
static tftp::Peer tftp_peer(const sockaddr_in &addr)
{
  return tftp::Peer{addr.sin_addr.s_addr, addr.sin_port};
}

// Sends the packet `out` of the TFTP server (in rt.work->tx) on `fd` to the peer it names; nothing for an empty one.
// Grenton task.
static void send_tftp(int fd, const tftp::Out &out)
{
  if (out.len == 0)
  {
    return;
  }
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_addr.s_addr = out.to.addr;
  to.sin_port = out.to.port;
  if (!send_to(fd, to, runtime().work->tx, out.len))
  {
    LOGW(kTag, "tftp send failed errno %d", errno);
  }
}

// Per-transaction trace of the TFTP flow (Z-862 audit A3-07): written and read by the grenton task only.
static tftp::TransferTrace s_tftp_trace;

// Logs the one summary line `done` of a TFTP transaction that has just ended, if any.  Grenton task.
static void log_tftp_summary(const std::optional<tftp::TraceTally> &done)
{
  if (done)
  {
    LOGT(kTag, "tftp transfer ended: %lu packets in, %lu out", static_cast<unsigned long>(done->in),
         static_cast<unsigned long>(done->out));
  }
}

// Logs the summary of a transaction that has just ended (`open`: the server still holds one).  Grenton task.
static void trace_tftp_end(bool open)
{
  log_tftp_summary(s_tftp_trace.after(open));
}

// Handles one TFTP datagram of `n` bytes in rt.work->rx from `from`: ignored while the integration is off; otherwise
// the server answers (sent to the peer it names on `fd`); a request or an ERROR answer is traced with the sender and
// the file name, the rest only counted for the summary at the end of the transaction.  Grenton task only.
static void handle_tftp_datagram(tftp::Server &server, int fd, std::size_t n, const sockaddr_in &from)
{
  Runtime &rt = runtime();
  if (!rt.enabled)
  {
    return;
  }
  supervisor::mark(supervisor::Task::Grenton, supervisor::Stage::GrentonTftp);
  const tftp::Out out =
      server.on_packet(rt.work->rx, n, tftp_peer(from), millis(), rt.work->tx, tftp::kMaxPacketSize);
  char file[40] = {};
  if (n >= 4 && (rt.work->rx[1] == 1 || rt.work->rx[1] == 2))
  {
    std::size_t i = 0;
    while (i + 1 < sizeof file && i + 2 < n && rt.work->rx[2 + i] != 0)
    {
      file[i] = static_cast<char>(rt.work->rx[2 + i]);
      ++i;
    }
    file[i] = '\0';
  }
  const std::uint8_t op = out.len >= 2 ? rt.work->tx[1] : 0;
  const std::uint8_t in_op = n >= 2 ? rt.work->rx[1] : 0;
  if (server.linger_replaced())
  {
    log_tftp_summary(s_tftp_trace.on_replaced());
  }
  if (s_tftp_trace.on_packet(in_op, op))
  {
    log_peer("tftp", from, static_cast<int>(n));
    LOGT(kTag, "tftp '%s' in %d out %u op %u", file[0] != '\0' ? file : "-", static_cast<int>(n),
         static_cast<unsigned>(out.len), static_cast<unsigned>(op));
  }
  send_tftp(fd, out);
  trace_tftp_end(server.transfer_open());
}

// Reads the waiting datagrams of `fd` (non-blocking, at most cfg::kGrentonRxPerStep and at most
// cfg::kGrentonDrainBudgetMs of work, Z-156): TFTP packets go to `server`, the others to the UDP
// protocol handler; an empty datagram is consumed and counts against the limit.  The rest waits in the lwIP queue
// for the next pass; true is returned then.  Grenton task only.
bool drain_socket(tftp::Server &server, int fd, bool tftp_sock)
{
  Runtime &rt = runtime();
  if (fd < 0 || rt.work == nullptr)
  {
    return false;
  }
  const std::uint32_t started = static_cast<std::uint32_t>(millis());
  for (unsigned i = 0; i < cfg::kGrentonRxPerStep; ++i)
  {
    // A burst of req: frames that each run Lua must not keep the task from blocking in its loop
    // delay, or the idle task of core 0 starves (task_loop::drain_step).
    if (i > 0 && task_loop::drain_step(started, static_cast<std::uint32_t>(millis()), cfg::kGrentonDrainBudgetMs) ==
                     task_loop::DrainStep::Stop)
    {
      return true;
    }
    sockaddr_in from{};
    socklen_t from_len = sizeof from;
    const ssize_t n = recvfrom(fd, rt.work->rx, kDatagram, 0, reinterpret_cast<sockaddr *>(&from), &from_len);
    const task_loop::RecvStep step = task_loop::recv_step(static_cast<long>(n));
    if (step == task_loop::RecvStep::Done)
    {
      return false;
    }
    if (step == task_loop::RecvStep::Skip)
    {
      continue;
    }
    // A req: may run Lua for up to cfg::kGrentonLuaSliceMs; feed per datagram so a burst of them
    // does not add up to a watchdog reset.
    supervisor::feed(supervisor::Task::Grenton);
    if (tftp_sock)
    {
      handle_tftp_datagram(server, fd, static_cast<std::size_t>(n), from);
    }
    else
    {
      log_peer("udp", from, static_cast<int>(n));
      handle_udp(rt.work->rx, static_cast<std::size_t>(n), from);
    }
  }
  return true;
}

// Feeds the watchdog and marks the supervisor stage for the network phase.
static void step_feed_and_mark()
{
  supervisor::feed(supervisor::Task::Grenton);
  supervisor::mark(supervisor::Task::Grenton, supervisor::Stage::GrentonNet);
}

// Applies configuration changes and the settings the engine mirrors (time configuration).
static void step_apply_configs()
{
  apply_config();
  engine::apply_settings();
}

// Polls device updates (TF-Bus modules), applies port-output updates a lock timeout left waiting and, on a board
// with 1-Wire, the automatic binding of new thermometers (A-131).
static void step_poll_devices()
{
  poll_device_update();
  apply_pending_updates();
  if constexpr (board::kFeatures.onewire)
  {
    poll_onewire_bind(host_now_ms());
  }
}

// Handles operator requests (forget project, reload scripts, release blocked Storage saves). Forget has priority over
// reload.
static void step_handle_operator_requests()
{
  const std::uint8_t requests = take_requests();
  const task_loop::RequestAction action = task_loop::decide_operator_request(
    requests, static_cast<std::uint8_t>(grenton::Request::Forget),
    static_cast<std::uint8_t>(grenton::Request::Reload));
  // Blocked Storage saves released by the operator (Z-874 A3-03); independent of forget / reload.
  const std::uint8_t storage_bits = static_cast<std::uint8_t>(grenton::Request::StorageRetry) |
                                    static_cast<std::uint8_t>(grenton::Request::StorageOverwrite);
  if ((requests & storage_bits) != 0)
  {
    release_storage_block((requests & static_cast<std::uint8_t>(grenton::Request::StorageOverwrite)) != 0);
  }
  if (action == task_loop::RequestAction::Forget)
  {
    forget_project();
  }
  else if (action == task_loop::RequestAction::Reload)
  {
    LOGI(kTag, "lua reload requested");
    engine::reload();
  }
}

// Notes openClu IP from the network module.
static void step_note_ip()
{
  note_ip_from_net();
}

// Sends the discovery answer if armed and time reached.
static void step_send_discovery(int udp_fd, std::uint32_t now)
{
  Runtime &rt = runtime();
  if (task_loop::should_send_discovery(rt.pending.armed, udp_fd, now, rt.pending.send_at))
  {
    flush_discovery();
  }
}

// Sends the refresh_modules answer if step() returns true.
static void step_send_refresh_modules(int udp_fd, std::uint32_t now, bool discovery_waits)
{
  Runtime &rt = runtime();
  if (task_loop::should_send_refresh_modules(rt.refresh_modules.step(now, discovery_waits), udp_fd))
  {
    flush_refresh_modules();
  }
}

// Sends the resp_refresh_config armed 1500 ms before (F-102) when it is due.
static void step_send_refresh_config(int udp_fd, std::uint32_t now)
{
  const PendingRefreshConfig &pending = runtime().refresh_config;
  if (task_loop::should_send_refresh_config(pending.armed, udp_fd, now, pending.send_at))
  {
    flush_refresh_config();
  }
}

// Drains the UDP and TFTP sockets and the TCP channel; the UDP frames wait in the socket while a resp_refresh_config
// is armed (the CLU receive task sleeps in _time_delay(1500) then) or a req_set_clu_ip waits for its bind (the CLU
// receive task is in ipcfg_bind_staticip); the TCP frames wait only during that bind (I-24); TFTP has its own task on
// the CLU and is always read.  Returns true when a socket still had data after its read budget.
static bool step_drain_sockets(tftp::Server &server, int udp_fd, int tftp_fd, std::uint32_t now)
{
  bool more = false;
  if (!task_loop::udp_receive_held(runtime().refresh_config.armed, set_clu_ip_holds_frames()))
  {
    more = drain_socket(server, udp_fd, false);
  }
  more = drain_socket(server, tftp_fd, true) || more;
  const bool tcp_held = proto::tcp::frames_held(set_clu_ip_holds_frames());
  tcp::step_incoming(tcp_held);
  tcp::step_qos(tcp_held, now);
  return more;
}

// Queues the emergency line when due (Z-106), advances the telnet log (port 23) and, on a board with the service
// console (built with Lua, whose console it is), the service shell (port 24).
static void step_telnet(std::uint32_t now)
{
  step_emergency_log(now);
  telnet_step(now);
  if constexpr (board::kFeatures.lua)
  {
    telnet_shell_step(now);
  }
}

// Runs the TFTP retransmission timer (a resend or "Excessive Retransmissions" goes out on `fd`) and closes the server
// when the 120 s window elapsed.
static void step_tftp_tick_and_close(tftp::Server &server, int fd)
{
  Runtime &rt = runtime();
  if (rt.tftp && rt.work != nullptr)
  {
    send_tftp(fd, server.tick(millis(), rt.work->tx, tftp::kMaxPacketSize));
  }
  // A transaction ended by the resend chain or aborted since the last pass gets its summary here.
  trace_tftp_end(server.transfer_open());
  if (tftp::close_due(rt.tftp, rt.tftp_opened_at, millis(), server.transfer_open()))
  {
    // Every end of the server drops its transaction (Z-583, Z-862): close_due() waits for none to be open.
    stop_tftp();
    LOGI(kTag, "tftp closed %lu ms after start_ftp", static_cast<unsigned long>(tftp::kCluOpenWindowMs));
    publish_status();
  }
}

// Publishes the current status to the dashboard and the memory rows of the task at most every
// cfg::kGrentonStatusPublishMs (Z-104); state changes publish the status at once on their own paths.
static void step_publish_status(std::uint32_t now)
{
  if (status_publish_due(now))
  {
    publish_status();
    engine::publish_memory();
  }
}

// TFTP socket: open only while the TFTP window is (-1 otherwise or when it could not open).  Grenton task only.
static int s_tftp_fd = -1;
// A failed TFTP socket open is logged once per window and retried after cfg::kGrentonTftpOpenRetryMs.
static bool s_tftp_open_failed = false;
static std::uint32_t s_tftp_retry_at = 0;

// Closes the TFTP socket when open and gives the borrowed socket back to the web server.  Grenton task.
static void close_tftp_socket()
{
  Runtime &rt = runtime();
  if (s_tftp_fd >= 0)
  {
    close(s_tftp_fd);
    s_tftp_fd = -1;
    LOGI(kTag, "tftp socket closed");
  }
  s_tftp_open_failed = false;
  rt.tftp_listen_ok = true;
  sockets::set_used(sockets::Service::Tftp, 0);
  sockets::want_tftp(false);
}

// Takes the TFTP socket from the web server's share (sockets::want_tftp lowers its client limit; the application loop
// closes the extra sessions) and opens UDP port 69 once the web server serves within cfg::kHttpClientsDuringTftp
// clients.  A failed open counts for the dashboard and arms the retry of step_tftp_socket.  Returns true when the
// socket is open.  Grenton task, only while the TFTP window is open (rt.tftp).
bool ensure_tftp_socket(std::uint32_t now)
{
  Runtime &rt = runtime();
  sockets::want_tftp(true);
  if (s_tftp_fd >= 0)
  {
    return true;
  }
  if (!socket_budget::tftp_may_open(true, sockets::http_clients(), cfg::kHttpClientsDuringTftp))
  {
    return false;
  }
  s_tftp_fd = open_udp(cfg::kGrentonTftpPort, !s_tftp_open_failed);
  if (s_tftp_fd < 0)
  {
    // The dashboard shows the failure once; the retry waits cfg::kGrentonTftpOpenRetryMs.
    s_tftp_open_failed = true;
    s_tftp_retry_at = now + cfg::kGrentonTftpOpenRetryMs;
    sockets::failed(sockets::Service::Tftp);
    if (rt.tftp_listen_ok)
    {
      rt.tftp_listen_ok = false;
      publish_status();
    }
    return false;
  }
  s_tftp_open_failed = false;
  sockets::set_used(sockets::Service::Tftp, 1);
  LOGI(kTag, "tftp socket open fd %d", s_tftp_fd);
  if (!rt.tftp_listen_ok)
  {
    rt.tftp_listen_ok = true;
    publish_status();
  }
  return true;
}

// The TFTP socket follows the window (operator 2026-10-15): req_start_ftp opens it before its reply
// (ensure_tftp_socket); while the window lasts this step retries an open that could not happen (web sessions above
// the share, or a failed open after cfg::kGrentonTftpOpenRetryMs); when the window ends the socket closes and the
// web server gets its share back.  Grenton task, every loop pass before the sockets are read.
static void step_tftp_socket(std::uint32_t now)
{
  const Runtime &rt = runtime();
  if (!rt.tftp)
  {
    if (s_tftp_fd >= 0 || sockets::tftp_wanted())
    {
      close_tftp_socket();
    }
    return;
  }
  if (s_tftp_fd < 0 && s_tftp_open_failed && !ms_clock::reached(now, s_tftp_retry_at))
  {
    sockets::want_tftp(true);
    return;
  }
  ensure_tftp_socket(now);
}

// Reports the socket use of the Grenton UDP port, telnet 23 and 24 (with the service console, built with Lua) and the
// TCP channel 2001 to the socket accounting (core/sockets.h; TFTP reports itself in step_tftp_socket).  Grenton task,
// every loop pass (atomic stores only).
static void step_report_sockets()
{
  const Runtime &rt = runtime();
  sockets::set_used(sockets::Service::GrentonUdp, rt.udp_fd >= 0 ? 1 : 0);
  sockets::set_used(sockets::Service::TelnetLog,
                    static_cast<std::uint8_t>((telnet_listening() ? 1 : 0) + (telnet_has_client() ? 1 : 0)));
  if constexpr (board::kFeatures.lua)
  {
    const TelnetShellState shell = telnet_shell_state();
    sockets::set_used(sockets::Service::TelnetShell,
                      static_cast<std::uint8_t>((shell.listening ? 1 : 0) + (shell.client ? 1 : 0)));
  }
  const unsigned tcp_used = (tcp::listening() ? 1u : 0u) + tcp::clients() + (tcp::qos_connected() ? 1u : 0u);
  sockets::set_used(sockets::Service::GrentonTcp, static_cast<std::uint8_t>(tcp_used));
}

// Sleeps `delay_ms`, woken early by a packet on the Grenton sockets (Z-217: like the CLU tasks, which block in their
// socket receive): select() on the UDP socket (unless its frames are held), the TFTP socket, the TCP channel and the
// sockets of the engine's objects (engine::add_wait_fds).  With
// `more_waiting` (a socket kept data after its read budget) it sleeps the plain delay, so the idle task gets time
// (Z-156); a failed select() falls back to the plain delay (logged once).  Grenton task.
static void sleep_or_wait(std::uint32_t delay_ms, bool more_waiting)
{
  Runtime &rt = runtime();
  if (!proto::tcp::sleep_on_sockets(more_waiting))
  {
    vTaskDelay(pdMS_TO_TICKS(delay_ms));
    return;
  }
  const bool udp_held = task_loop::udp_receive_held(rt.refresh_config.armed, set_clu_ip_holds_frames());
  const proto::tcp::WaitSet wait = proto::tcp::wait_set(udp_held, false, false);
  fd_set readable;
  FD_ZERO(&readable);
  int max_fd = -1;
  if (wait.udp && rt.udp_fd >= 0)
  {
    FD_SET(rt.udp_fd, &readable);
    max_fd = rt.udp_fd;
  }
  if (s_tftp_fd >= 0)
  {
    FD_SET(s_tftp_fd, &readable);
    max_fd = s_tftp_fd > max_fd ? s_tftp_fd : max_fd;
  }
  tcp::add_wait_fds(readable, max_fd, proto::tcp::frames_held(set_clu_ip_holds_frames()));
  engine::add_wait_fds(readable, max_fd);
  // No socket to wait on, or no time to wait: the plain delay (a zero select would not yield the core).
  if (max_fd < 0 || delay_ms == 0)
  {
    vTaskDelay(pdMS_TO_TICKS(delay_ms));
    return;
  }
  timeval timeout{};
  timeout.tv_sec = static_cast<time_t>(delay_ms / 1000u);
  timeout.tv_usec = static_cast<suseconds_t>((delay_ms % 1000u) * 1000u);
  static bool s_select_failed = false;
  if (select(max_fd + 1, &readable, nullptr, nullptr, &timeout) >= 0)
  {
    s_select_failed = false;
    return;
  }
  if (!s_select_failed)
  {
    s_select_failed = true;
    LOGW(kTag, "loop select failed errno %d, plain delay", errno);
  }
  vTaskDelay(pdMS_TO_TICKS(delay_ms));
}

namespace
{

// Loop diagnostics of the running window (Z-104) and the finished window waiting for its publication; grenton task
// only (the published copy is Runtime::loop_report under status_mu).
task_loop::LoopMeter s_loop_meter;
task_loop::LoopReport s_loop_done;

// Times one step of the loop pass for the loop diagnostics (Z-104): microseconds from construction to destruction.
class StepTimer
{
public:
  // Starts the timer of step `step`.
  explicit StepTimer(task_loop::LoopStep step) : step_(step), start_us_(esp_timer_get_time()) {}
  // Adds the elapsed time to the step.
  ~StepTimer()
  {
    s_loop_meter.step(step_, static_cast<std::uint32_t>(esp_timer_get_time() - start_us_));
  }
  StepTimer(const StepTimer &) = delete;
  StepTimer &operator=(const StepTimer &) = delete;

private:
  task_loop::LoopStep step_;
  std::int64_t start_us_;
};

} // namespace

// Ends the pass in the loop diagnostics and publishes a finished window under status_mu (a busy lock skips this
// window's publication; the next one comes 10 s later).  Grenton task.
static void note_loop_pass(const task_loop::LoopDelay &delay, std::uint32_t waited_ms, bool more_waiting)
{
  s_loop_meter.pass(delay.cause, delay.ms, waited_ms, more_waiting);
  if (!s_loop_meter.roll(static_cast<std::uint32_t>(millis()), cfg::kGrentonLoopStatsWindowMs, s_loop_done))
  {
    return;
  }
  Runtime &rt = runtime();
  rtos::MutexLock lock(rt.status_mu, pdMS_TO_TICKS(cfg::kGrentonLockWaitMs));
  if (lock.locked())
  {
    rt.loop_report = s_loop_done;
  }
}

// Computes the loop delay (also up to the TFTP retransmission timer of `server` and the engine's module outputs and
// bus objects, engine::fill_loop_delay), sleeps or waits on the sockets and records the pass in the loop diagnostics.
static void step_compute_delay_and_sleep(std::uint32_t now, const tftp::Server &server, bool more_waiting)
{
  Runtime &rt = runtime();
  task_loop::LoopDelayInput delay_in;
  delay_in.now = now;
  delay_in.max_loop_ms = cfg::kGrentonLoopMaxMs;
  delay_in.discovery_armed = rt.pending.armed;
  delay_in.discovery_send_at = rt.pending.send_at;
  delay_in.refresh_modules_armed = rt.refresh_modules.armed();
  delay_in.refresh_modules_left_ms = rt.refresh_modules.left_ms();
  delay_in.refresh_config_armed = rt.refresh_config.armed;
  delay_in.refresh_config_send_at = rt.refresh_config.send_at;
  delay_in.tftp_left_ms = server.timer_left_ms(static_cast<std::uint32_t>(millis()));
  engine::fill_loop_delay(delay_in, now);
  const task_loop::LoopDelay delay = task_loop::compute_loop_delay_cause(delay_in);
  const std::uint32_t before = static_cast<std::uint32_t>(millis());
  {
    const StepTimer timer(task_loop::LoopStep::Sleep);
    sleep_or_wait(delay.ms, more_waiting);
  }
  note_loop_pass(delay, static_cast<std::uint32_t>(millis()) - before, more_waiting);
}

// Allocator of the TFTP transaction state: PSRAM first (psram::allocate), freed with psram::release.
static void *tftp_alloc(std::size_t bytes)
{
  return psram::allocate(bytes);
}

// Time of the next open of the Grenton UDP socket after a failed one (Z-862 audit A3-10).  Grenton task only.
static std::uint32_t s_udp_retry_at = 0;

// Opens the Grenton UDP socket (1234) into rt.udp_fd; a failure is logged and counted by the socket accounting only on
// the first attempt (`first`), later attempts are silent until one succeeds, which is logged and published.  The retry
// period is the one of the TFTP socket: both wait for the same lwIP socket table to free a slot.  Grenton task.
static void open_grenton_udp(std::uint32_t now, bool first)
{
  Runtime &rt = runtime();
  const int udp = open_udp(cfg::kGrentonUdpPort, first);
  rt.udp_fd = udp;
  rt.udp_ok = udp >= 0;
  if (udp < 0)
  {
    if (first)
    {
      sockets::failed(sockets::Service::GrentonUdp);
    }
    s_udp_retry_at = now + cfg::kGrentonUdpOpenRetryMs;
    return;
  }
  if (!first)
  {
    LOGI(kTag, "udp %u opened on retry, fd %d", static_cast<unsigned>(cfg::kGrentonUdpPort), udp);
    publish_status();
  }
}

// Retries the Grenton UDP socket that could not open at start (Z-862 audit A3-10).  Grenton task, every loop pass
// before the sockets are read.
static void step_udp_socket(std::uint32_t now)
{
  if (proto::udp_reopen_due(runtime().udp_fd >= 0, now, s_udp_retry_at))
  {
    open_grenton_udp(now, false);
  }
}

// Opens the Grenton UDP socket (1234) and the TCP listener (2001) and publishes the status; the TFTP socket (69)
// opens only with its window (step_tftp_socket).  Grenton task, at start.
static void open_sockets()
{
  Runtime &rt = runtime();
  open_grenton_udp(millis(), true);
  const int udp = rt.udp_fd;
  rt.tftp_listen_ok = true;
  tcp::open_listener();
  publish_status();
  LOGI(kTag, "listening udp %u fd %d", static_cast<unsigned>(cfg::kGrentonUdpPort), udp);
}

// One pass of the grenton loop: network and frames, files, telnet, port queues, the engine (bus objects, project,
// SmartPanel), client reports, saves, logs, the status, then the sleep (woken by a packet, Z-217).  Grenton task.
static void loop_pass(tftp::Server &server, FileStore &files)
{
  Runtime &rt = runtime();
  const std::uint32_t now = millis();
  step_udp_socket(now);
  // Read every pass: the socket may open later than the start (A3-10).
  const int udp = rt.udp_fd;
  using task_loop::LoopStep;
  step_feed_and_mark();
  // Each block is one step of the loop diagnostics (Z-104): its time goes to the step's counter.
  {
    const StepTimer t(LoopStep::Configs);
    step_apply_configs();
  }
  {
    const StepTimer t(LoopStep::Devices);
    step_poll_devices();
    // Tree names a busy lock kept back at the last load (MD-8).
    retry_element_names();
    step_handle_operator_requests();
    // The one project load retry after a file read error (Z-881).
    step_read_retry(now);
    step_note_ip();
  }
  {
    const StepTimer t(LoopStep::Discovery);
    step_send_discovery(udp, now);
    step_send_refresh_modules(udp, now, rt.pending.armed);
    step_send_refresh_config(udp, now);
  }
  {
    const StepTimer t(LoopStep::SetCluIp);
    step_set_clu_ip_bind(now);
  }
  {
    const StepTimer t(LoopStep::TftpSocket);
    step_tftp_socket(now);
  }
  bool more_waiting = false;
  {
    const StepTimer t(LoopStep::Drain);
    more_waiting = step_drain_sockets(server, udp, s_tftp_fd, now);
  }
  {
    const StepTimer t(LoopStep::ConfigJson);
    step_config_json(now);
  }
  {
    const StepTimer t(LoopStep::Telnet);
    step_telnet(now);
  }
  {
    const StepTimer t(LoopStep::WatchdogLog);
    step_watchdog_log(panel_epoch() != 0);
  }
  {
    const StepTimer t(LoopStep::PortIo);
    engine::step_port_io(now, rt.sn);
  }
  {
    const StepTimer t(LoopStep::Gate);
    engine::step_gate(now);
  }
  {
    const StepTimer t(LoopStep::LuaPanel);
    engine::step(now);
  }
  {
    const StepTimer t(LoopStep::ClientReports);
    engine::send_client_reports(udp, now);
  }
  {
    const StepTimer t(LoopStep::Persist);
    engine::step_persist(now);
  }
  {
    const StepTimer t(LoopStep::TftpTick);
    step_tftp_tick_and_close(server, s_tftp_fd);
  }
  {
    const StepTimer t(LoopStep::Logs);
    step_report_sockets();
    engine::step_logs();
  }
  {
    const StepTimer t(LoopStep::Publish);
    step_publish_status(static_cast<std::uint32_t>(millis()));
  }
  step_compute_delay_and_sleep(now, server, more_waiting);
}

// Body of the grenton task: allocates the workspace, mounts the file store, opens the engine and loads the project,
// then serves UDP/TFTP/TCP/telnet, the port queues and the engine forever.
void task(void *arg)
{
  // Boot memory step of the task itself: from the free RAM before its creation (passed by grenton::start) to now.
  mem_steps::end("task", kTag, static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(arg)));
  supervisor::register_task(supervisor::Task::Grenton);
  // The engine runs only on this task (the Lua engine guards its C stack).
  engine::attach_task();
  Runtime &rt = runtime();
  std::uint32_t mark = mem_steps::begin();
  void *mem = alloc_workspace();
  mem_steps::end("workspace", kTag, mark);
  if (mem == nullptr)
  {
    LOGE(kTag, "workspace alloc failed (%u B)", static_cast<unsigned>(sizeof(Workspace)));
    publish_status();
    while (true)
    {
      supervisor::feed(supervisor::Task::Grenton);
      vTaskDelay(pdMS_TO_TICKS(cfg::kGrentonLoopMaxMs));
    }
  }
  rt.work = new (mem) Workspace{};
  rt.work_ready.store(true, std::memory_order_release);
  rt.workspace_ok = true;
  LOGI(kTag, "workspace %u B", static_cast<unsigned>(sizeof(Workspace)));
  esp_read_mac(rt.mac, ESP_MAC_WIFI_STA);
  std::memcpy(rt.report_mac, rt.mac, sizeof rt.report_mac);
  mark = mem_steps::begin();
  apply_config();
  static FileStore files(generated_file, nullptr);
  rt.files = &files;
  supervisor::mark(supervisor::Task::Grenton, supervisor::Stage::GrentonStore);
  if (!files.mount(identity_name()))
  {
    LOGW(kTag, "file store unavailable, generated files only");
  }
  else
  {
    rt.files_ok = true;
  }
  mem_steps::end("file store", kTag, mark);
  // Telnet log queue; its buffer lives in the Workspace (PSRAM first).
  {
    telnetlog::Clock tel_clock;
    tel_clock.now_ms = host_now_ms;
    tel_clock.local_time = local_time_cb;
    rt.telnet.init(rt.work->telnet_buf, sizeof rt.work->telnet_buf, tel_clock);
  }
  mark = mem_steps::begin();
  ensure_devices();
  mem_steps::end("module list", kTag, mark);
  mark = mem_steps::begin();
  engine::install_hooks();
  mem_steps::end("tree names", kTag, mark);
  engine::open();
  mark = mem_steps::begin();
  open_sockets();

  tftp::Config tftp_cfg;
  tftp_cfg.max_file_bytes = cfg::kGrentonFileMaxBytes;
  tftp_cfg.max_store_bytes = cfg::kGrentonStoreMaxBytes;
  // The transaction state lives only for its transfer, in PSRAM (CLAUDE.md §4).
  tftp_cfg.alloc = tftp_alloc;
  tftp_cfg.release = psram::release;
  tftp::Server server(files, tftp_cfg);
  rt.tftp_server = &server;
  mem_steps::end("sockets", kTag, mark);
  LOGI(kTag, "stack watermark %u B", static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
  // The first l_system_loop of the CLU requests CONFIG.JSON (handle_config_generate(false), F-102).
  arm_config_json(millis());

  while (true)
  {
    // The full hardware test pauses the emulation (Z-1016); the loop pass waits until it ends.
    if (!pause_step())
    {
      loop_pass(server, files);
    }
  }
}

} // namespace grenton::internal
