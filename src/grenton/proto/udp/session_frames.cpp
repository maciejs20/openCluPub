// Handlers of the Grenton session frames (grenton task only, called by handle_frame()): the CLU body rewrites of a
// req:/resp: frame (the engine runs req: and resp:, grenton/engine.h), req_refresh_config (answered 1500 ms later
// from the task loop, flush_refresh_config()), req_diagnostic_refresh, req_check_alive, req_get_measurementkey and
// req_diagnostic_pack (TCP only).  Each answer is sealed with the current key and IV at send time and goes back on
// the route of the request.

#include "grenton/internal/runtime.h"

#include <Arduino.h>

#include <netinet/in.h>
#include <optional>

#include "client_source.h"
#include "grenton/engine.h"
#include "grenton/proto/udp/frame_handlers.h"
#include "task_loop.h"
#include "tcp_channel.h"
#include "udp_dispatch.h"

namespace grenton::internal
{

// The four CLU body rewrites for a frame of `ctx` (client_source.h) into the rewrite buffers of the frame; the body
// itself when none matched. A TCP frame has the sender 0.0.0.0:0, so clientRegister registers that address and its
// reports are lost like on the CLU. Grenton task.
std::string_view rewrite_body(const FrameContext &ctx, const proto::ReqMessage &req)
{
  proto::ReqSource src;
  src.ip = ntohl(ctx.route.peer.sin_addr.s_addr);
  src.port = ntohs(ctx.route.peer.sin_port);
  src.session = req.session;
  src.cipher_len = ctx.cipher_len;
  return proto::substitute_req_body(req.body, src, ctx.sub, ctx.sub_tmp, ctx.sub_cap);
}

// Arms the CONFIG.JSON request and the answer: handle_config_generate(true) waits _time_delay(1500) in the CLU UDP
// task before UDPs_SendRefreshConfigResponse (dump 0xbd4ea..0xbd504, 0xc455c, F-102), so the answer is armed for
// 1500 ms later and the task loop sends it (flush_refresh_config()); the grenton task does not block meanwhile.
// Grenton task, from handle_frame().
void handle_refresh_config(const FrameContext &ctx)
{
  const auto now = static_cast<std::uint32_t>(millis());
  arm_config_json(now);
  PendingRefreshConfig &pending = runtime().refresh_config;
  pending.armed = true;
  pending.send_at = task_loop::refresh_config_send_at(now);
  pending.route = ctx.route;
}

// Sends the due "resp_refresh_config:<ip>:00000000" with the address of the moment (UDPS_MYIPADDR is read after the
// delay) and disarms it.  Grenton task, from the task loop.
void flush_refresh_config()
{
  PendingRefreshConfig &pending = runtime().refresh_config;
  pending.armed = false;
  char text[proto::kRefreshReplyText];
  proto::format_refresh_config_reply(text, sizeof text, runtime().ip);
  send_frame(pending.route, text);
}

// Writes m:DIAGNOSTIC_PACK.JSON and answers resp_diagnostic_refresh for the session (SUCCESS, or ERROR:2 when the
// file was not written, F-102); a frame without a session in field 3 stays unanswered.  Grenton task, from
// handle_frame().
void handle_diagnostic_refresh(const FrameContext &ctx)
{
  const std::optional<proto::SessionRequest> parsed = proto::parse_session_field3(ctx.text);
  if (!parsed)
  {
    return;
  }
  char text[proto::kDiagnosticReplyText];
  const bool written = write_diagnostic_pack();
  proto::format_diagnostic_reply(text, sizeof text, parsed->session, written);
  send_frame(ctx.route, text);
}

// Answers resp_check_alive for the session of field 3; a frame without it stays unanswered.
// Grenton task, from handle_frame().
void handle_check_alive(const FrameContext &ctx)
{
  const std::optional<proto::SessionRequest> parsed = proto::parse_session_field3(ctx.text);
  if (!parsed)
  {
    return;
  }
  char text[proto::kCheckAliveReplyText];
  proto::format_check_alive_reply(text, sizeof text, parsed->session);
  send_frame(ctx.route, text);
}

// Answers resp_get_measurementkey with the MeasurementKey of the CLU object (CLU:set(34, …)) or nil
// (FUN_000c2606, 5.15.24 N:144308); a frame without a session in field 3 stays unanswered.  Grenton task, from
// handle_frame(), the same task that runs the engine, so the key is read without a lock.
void handle_measurement_key(const FrameContext &ctx)
{
  const std::optional<proto::SessionRequest> parsed = proto::parse_session_field3(ctx.text);
  if (!parsed)
  {
    return;
  }
  char text[proto::kMeasurementKeyReplyText];
  proto::format_measurement_key_reply(text, sizeof text, parsed->session, engine::measurement_key());
  send_frame(ctx.route, text);
}

// Answers resp_diagnostic_pack with the session of field 3 and an empty body (diagnosticPackReq builds the JSON but
// sends a zeroed message, N4) on an accepted TCP connection only; over UDP or on the QoS link, and without a
// session, the frame stays unanswered.  Grenton task, from handle_frame().
void handle_diagnostic_pack(const FrameContext &ctx)
{
  const auto conn = static_cast<proto::tcp::Conn>(ctx.route.kind);
  if (!proto::tcp::answers_diagnostic_pack(conn))
  {
    return;
  }
  const std::optional<proto::SessionRequest> parsed = proto::parse_session_field3(ctx.text);
  if (!parsed)
  {
    return;
  }
  char text[proto::kDiagnosticPackReplyText];
  proto::format_diagnostic_pack_reply(text, sizeof text, parsed->session);
  send_frame(ctx.route, text);
}

} // namespace grenton::internal
