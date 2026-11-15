// Handlers of the Grenton frames that open and close the configuration session (grenton task only,
// called by handle_frame()): req_start_ftp, req_tftp_stop and req_reset. They run on the frame type alone (the CLU
// reads no field of them) and answer sealed with the current key and IV.  The port 24 `tftpd start` /
// `tftpd stop` open and close the same TFTP server.

#include "grenton/internal/runtime.h"

#include <Arduino.h>
#include <lwip/sockets.h>

#include "core/log.h"
#include "grenton/proto/tcp/tcp.h"
#include "grenton/proto/udp/frame_handlers.h"
#include "task_loop.h"
#include "udp_dispatch.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";

// task_loop::TakeQueued of the UDP socket (`ctx` = the descriptor): reads one waiting datagram without waiting into
// a small buffer (UDP drops the rest of a longer one) and discards it; true when one was there.  Grenton task.
bool take_queued_udp(void *ctx)
{
  const int fd = *static_cast<const int *>(ctx);
  if (fd < 0)
  {
    return false;
  }
  std::uint8_t scrap[16];
  return recvfrom(fd, scrap, sizeof scrap, MSG_DONTWAIT, nullptr, nullptr) >= 0;
}

// FUN_0008de74: writes the project pair to NVS when the key store needs it.  A failed write is logged and shown
// on the dashboard (key_store_failed); req_start_ftp continues like the CLU, which ignores the result.
// Grenton task.
void store_project_key()
{
  Runtime &rt = runtime();
  proto::KeyPair pair;
  const proto::StartFtpStep step = proto::start_ftp_step(rt.keys->start_ftp(pair));
  bool stored = false;
  if (step == proto::StartFtpStep::StoreThenStart)
  {
    stored = keys_nvs::save(pair);
    if (stored)
    {
      rt.keys->commit_persisted(pair);
      LOGT(kTag, "start_ftp key stored");
    }
    else
    {
      LOGW(kTag, "project key was not stored");
    }
  }
  rt.key_store_failed = proto::key_store_failed_after(step, stored, rt.key_store_failed);
}

// Opens the TFTP server and starts its 120 s count (F-71). Grenton task.
void start_tftp()
{
  Runtime &rt = runtime();
  rt.tftp_opened_at = millis();
  rt.tftp = true;
  if (rt.files != nullptr)
  {
    rt.files->set_active(true);
  }
}

// RTCS results of TFTPSRV_init and TFTPSRV_stop (Shell_TFTPd dump:266061, F-102).
constexpr std::uint32_t kTftpAlreadyRunning = 0x1140;
constexpr std::uint32_t kTftpNotRunning = 0x1141;
// openClu's result when the TFTP socket cannot open yet (web sessions above the share, or a failed open); any non-zero
// result makes the shell print the CLU's "Unable to start TFTP Server, error = 0x%x" line.
constexpr std::uint32_t kTftpSocketUnavailable = 0x1142;

} // namespace

// Ends the running TFTP transaction, if any (a write aborted with its `.tmp`, a read closed), without switching the
// server off: the file store may then close or remove files under it (format, forget) and the client gets no cut file
// as a success (Z-862 audit A3-11, Z-583).  Grenton task.
void abort_tftp_transfer()
{
  Runtime &rt = runtime();
  if (rt.tftp_server != nullptr)
  {
    rt.tftp_server->abort();
  }
}

// Switches the TFTP server off, aborts its transaction (TFTPSRV_stop ends the server task with it, Z-583) and tells
// the file store.  The one way to end TFTP: the stop request, the end of the 120 s window, req_reset, a Secret Key
// change, the integration switched off and the project forget (Z-862 audit A3-01).  Grenton task.
void stop_tftp()
{
  Runtime &rt = runtime();
  rt.tftp = false;
  abort_tftp_transfer();
  if (rt.files != nullptr)
  {
    rt.files->set_active(false);
  }
}

// `tftpd start`: TFTPSRV_init opens the server (closed again by the window, like after req_start_ftp) or fails while
// it runs.  The socket opens before the result, like TFTPSRV_init; when it cannot open yet the window stays on (the
// task retries) and the result is an error.  Grenton task.
std::uint32_t shell_tftp_start()
{
  if (runtime().tftp)
  {
    return kTftpAlreadyRunning;
  }
  start_tftp();
  const bool open = ensure_tftp_socket(millis());
  LOGI(kTag, "tftp started from the shell, socket %s", open ? "open" : "not open");
  publish_status();
  return open ? 0 : kTftpSocketUnavailable;
}

// `tftpd stop`: TFTPSRV_stop closes the server or fails while it does not run.  Grenton task.
std::uint32_t shell_tftp_stop()
{
  if (!runtime().tftp)
  {
    return kTftpNotRunning;
  }
  stop_tftp();
  LOGI(kTag, "tftp stopped from the shell");
  publish_status();
  return 0;
}

// Stores the project key if needed, starts the TFTP server, opens its socket and only then answers: resp:OK with the
// socket open, resp:ERROR when it cannot open yet (the CLU replies after TFTPSRV_init).  OM sends its RRQ about 1 ms
// after the reply, so a later open would lose it.  On ERROR the window stays on; the task opens the socket on a
// later pass and OM's next start_ftp gets OK.  No waiting here.  Grenton task, from handle_frame().
void handle_start_ftp(const FrameContext &ctx)
{
  Runtime &rt = runtime();
  store_project_key();
  // F-71: the CLU counts its 120 s from the start of the server; a start_ftp while it runs does not
  // restart the count.
  if (proto::tftp_clock_starts(rt.tftp))
  {
    start_tftp();
  }
  const bool open = ensure_tftp_socket(millis());
  if (!open)
  {
    LOGW(kTag, "start_ftp: tftp socket not open, resp:ERROR");
  }
  send_frame(ctx.route, proto::start_ftp_reply(open));
  publish_status();
}

// Stops the TFTP server: resp:OK when it ran, resp:ERROR when it did not (TFTPSRV_stop 0x1141).  Grenton task,
// from handle_frame().
void handle_tftp_stop(const FrameContext &ctx)
{
  const bool running = runtime().tftp;
  stop_tftp();
  send_frame(ctx.route, proto::tftp_stop_reply(running));
  publish_status();
}

// Stops TFTP, puts the keys back to the boot state (A-1: stored project key, else the Grenton key), cancels the
// delayed answers, reloads the scripts, drops the datagrams queued meanwhile (the CLU reboot loses them, Z-585) and
// answers resp_reset with the panel address by UDP to the packet source
// (R6; a TCP frame has the source 0.0.0.0, so that answer is lost like on the CLU); then every TCP connection is
// closed, as the reboot of the CLU drops them (A-1, operator 2026-10-14 N5).  Grenton task, from handle_frame().
void handle_reset(const FrameContext &ctx)
{
  Runtime &rt = runtime();
  stop_tftp();
  rt.keys->reset();
  // The CLU reboots here, so delayed discovery and refresh_modules answers are never sent.
  rt.pending.armed = false;
  rt.refresh_modules.cancel();
  engine::reload();
  // Before the reply: what is queued now arrived during the "reboot"; frames after the reply go through the F-43 gate.
  const unsigned dropped = task_loop::drop_queued(&take_queued_udp, &rt.udp_fd, cfg::kGrentonResetDropMax);
  if (dropped > 0)
  {
    LOGI(kTag, "reset: %u queued datagram(s) dropped", dropped);
  }
  char text[proto::kResetReplyText];
  proto::format_reset_reply(text, sizeof text, rt.ip);
  LOGT(kTag, "reset reply %s", text);
  Route source;
  source.kind = RouteKind::Udp;
  source.peer = ctx.route.peer;
  send_frame(source, text);
  tcp::close_all();
  publish_status();
}

} // namespace grenton::internal
