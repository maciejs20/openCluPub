// req: and resp: frames of the static engine (src/grenton/lite/, built only without Lua; engine::handle_req and
// handle_resp, called by handle_frame() for UDP and TCP): the CLU's body rewrites (F-34), the route of the frame (no
// executor: the fixed answer; before OnInit: dropped, F-43), the executor's answer through the req: grammar of the
// static engine sent as resp: sealed with the current key (not to the panel's own address), a refused body or a
// failed call left unanswered (F-31, A-104) with its log and dashboard note; the resp: of a remote call to the body
// waiting for it; the MeasurementKey and the QoS peers of the CLU object.  Grenton task only.

#include "grenton/lite/lite.h"

#include <cstdio>

#include <cstring>
#include <optional>
#include <string_view>

#include "req_log_gate.h"
#include "udp_dispatch.h"

#include "app/app_config.h"
#include "core/log.h"
#include "grenton/proto/udp/frame_handlers.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";
// A log entry holds 200 characters; a longer req: goes out whole in several lines.
constexpr std::size_t kReqLogChunk = 160;

// "Already reported" state of the unanswered req: log (Z-862 audit A3-06).  Grenton task only.
proto::ReqLogGate s_req_log;

// Logs how many repeats of the last logged unanswered req: were not logged, when there were any.  Grenton task.
void log_req_repeats(std::uint32_t repeats)
{
  if (repeats != 0)
  {
    LOGW(kTag, "req not answered: %lu repeat(s) of the previous one not logged", static_cast<unsigned long>(repeats));
  }
}

// An answered req: ends the reported condition: its unlogged repeats are reported once.  Grenton task.
void note_req_answered()
{
  log_req_repeats(s_req_log.on_answered());
}

// Polish dashboard note of a body without an answer (lua_req, the Lua engine's diag field).
const char *note_of(bool refused, grenton::static_script::NoAnswer why)
{
  if (refused)
  {
    return "req: forma spoza silnika LITE";
  }
  switch (why)
  {
  case grenton::static_script::NoAnswer::NoCheckAlive:
    return "req: brak checkAlive w main.lua";
  case grenton::static_script::NoAnswer::ReportTooLong:
    return "req: raport klienta za długi";
  case grenton::static_script::NoAnswer::ClientMemory:
    return "req: brak pamięci na klienta";
  default:
    return "req: błąd wywołania obiektu";
  }
}

// Logs a req: that gets no answer: the repeats of the previous one first, then the reason and the whole body in
// log-sized chunks.  Grenton task.
void log_req_body(std::uint32_t repeats, std::string_view body, const char *why)
{
  log_req_repeats(repeats);
  LOGW(kTag, "req not answered: %s", why);
  for (std::size_t off = 0; off < body.size(); off += kReqLogChunk)
  {
    const std::size_t n = body.size() - off < kReqLogChunk ? body.size() - off : kReqLogChunk;
    LOGW(kTag, "req body +%u: %.*s", static_cast<unsigned>(off), static_cast<int>(n), body.data() + off);
  }
}

// Logs a req: that gets no answer (a repeat of the last logged reason and body only counted, A3-06); the dashboard
// note when it changes.  Grenton task.
void note_not_answered(std::string_view body, const char *why)
{
  Runtime &rt = internal::runtime();
  const proto::ReqLogDecision d = s_req_log.on_unanswered(why, "", body);
  if (d.log)
  {
    log_req_body(d.repeats, body, why);
  }
  if (proto::req_note_changes_on_reject(rt.req_note, why))
  {
    std::snprintf(rt.req_note, sizeof rt.req_note, "%s", why);
    publish_status();
  }
}

// Runs the body through the executor; true – rt.work->req_result holds the answer to send now.  The body is copied
// into the workspace (the grammar decodes strings in place); a body longer than the buffer is refused by its length.
bool evaluate(const FrameContext &ctx, const proto::ReqMessage &req)
{
  Runtime &rt = internal::runtime();
  const std::string_view body = rewrite_body(ctx, req);
  char *buf = rt.work->req_text;
  const std::size_t copy = body.size() < sizeof rt.work->req_text - 1 ? body.size() : sizeof rt.work->req_text - 1;
  std::memcpy(buf, body.data(), copy);
  buf[copy] = '\0';
  const static_engine::ReqResult r = lite().engine.answer(buf, body.size(), rt.work->req_result);
  if (!r.answered)
  {
    note_not_answered(body, note_of(r.refused, r.why));
    return false;
  }
  note_req_answered();
  if (proto::req_note_clears_on_answer(rt.req_note))
  {
    rt.req_note[0] = '\0';
    publish_status();
  }
  return true;
}

} // namespace

} // namespace grenton::internal

namespace grenton::engine
{

// Handles one req: frame: drop, fixed answer without the executor, or the executor's answer.  Grenton task, from
// handle_frame().
void handle_req(const internal::FrameContext &ctx)
{
  using namespace internal;
  Runtime &rt = internal::runtime();
  const LiteState &l = lite();
  const std::optional<proto::ReqMessage> parsed = proto::parse_req(ctx.text);
  const proto::ReqRoute route =
      proto::route_req(parsed.has_value(), rt.scripts_loaded, rt.work != nullptr, l.open, l.open && l.engine.ready());
  if (route == proto::ReqRoute::Drop)
  {
    return;
  }
  if (route == proto::ReqRoute::Fallback)
  {
    proto::req_fallback_result(parsed->body, rt.sn, rt.work->req_result, sizeof rt.work->req_result);
  }
  else if (!evaluate(ctx, *parsed))
  {
    return;
  }
  send_resp(ctx.route, parsed->session, rt.work->req_result);
}

// The resp: of a remote call to the body waiting on its session with its answer text (after the body rewrites, as the
// Lua engine passes it to remote_cont): the value of an argument of another CLU (Z-740).  A bad frame is dropped.
void handle_resp(const internal::FrameContext &ctx)
{
  using namespace internal;
  const std::optional<proto::ReqMessage> parsed = proto::parse_req(ctx.text);
  if (!parsed || !lite().open)
  {
    return;
  }
  lite().engine.deliver_remote(parsed->session, rewrite_body(ctx, *parsed));
}

// The MeasurementKey feature of the CLU object (CLU:set(34, ...)); "" while none is set.
const char *measurement_key()
{
  return internal::lite().engine.measurement_key();
}

// The QoS peer list stays empty on the static engine: QoS is 0 while om.lua builds its RemoteClu objects (OnInit sets
// it later), so no object adds its address (FUN_000c44f6).
std::size_t qos_peer_count()
{
  return 0;
}

// No peer: 0 for every index.
std::uint32_t qos_peer(std::size_t)
{
  return 0;
}

// The static engine answers every req: at once: nothing waits for a TCP client.
void forget_client(std::int8_t) {}

} // namespace grenton::engine
