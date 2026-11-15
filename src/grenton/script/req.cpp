// Handler of req: frames of the Lua engine (src/grenton/script/, built only with Lua; engine::handle_req, called by
// handle_frame() for UDP and TCP): runs the body in the Lua VM after the CLU's body rewrites (F-34, mqttRegister /
// clientRegister / clientDestroy / mqttDestroy), answers resp: sealed with the current key (not to the panel's own
// address), defers the answer of a function that waits and sends it when the Vm finished it, and leaves errors
// unanswered (F-31) with a dashboard note.  Grenton task only.

#include "grenton/script/script.h"

#include <Arduino.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <netinet/in.h>
#include <optional>
#include <span>
#include <string_view>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "deferred_req.h"
#include "grenton/proto/udp/frame_handlers.h"
#include "grenton/script/smartpanel/panel_hooks.h"
#include "message_fit.h"
#include "req_eval.h"
#include "req_log_gate.h"
#include "udp_dispatch.h"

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

// Logs "req not answered: <why> (<detail>)", the detail fitted (runtime::fit_message) into the room the log entry
// (cfg::kLogTextMax characters with the "<tag>: " prefix of applog::write) leaves after the rest, so the end of a
// long Lua error, its cause, stays in the log (a coroutine.wrap recursion puts about 200 position prefixes before
// "C stack overflow").  Grenton task.
void log_not_answered(const char *why, const char *detail)
{
  if (detail == nullptr || detail[0] == '\0')
  {
    LOGW(kTag, "req not answered: %s", why);
    return;
  }
  constexpr std::size_t kFixed = sizeof "req not answered:  ()" - 1;
  const std::size_t used = std::strlen(kTag) + 2 + kFixed + std::strlen(why);
  const std::size_t room = used < cfg::kLogTextMax ? cfg::kLogTextMax - used : 0;
  char fitted[cfg::kLogTextMax + 1];
  runtime::fit_message(fitted, room + 1, detail);
  LOGW(kTag, "req not answered: %s (%s)", why, fitted);
}

// Logs a req: that gets no answer, with the reason and the whole body in log-sized chunks; a repeat of the last logged
// reason, detail and body is only counted (A3-06).  Grenton task.
void log_rejected_req(std::string_view body, const char *why, const char *detail)
{
  const proto::ReqLogDecision d = s_req_log.on_unanswered(why, detail != nullptr ? detail : "", body);
  if (!d.log)
  {
    return;
  }
  log_req_repeats(d.repeats);
  log_not_answered(why, detail);
  if (body.empty())
  {
    LOGW(kTag, "req body: (empty)");
    return;
  }
  for (std::size_t off = 0; off < body.size(); off += kReqLogChunk)
  {
    const std::size_t n = body.size() - off < kReqLogChunk ? body.size() - off : kReqLogChunk;
    LOGW(kTag, "req body +%u: %.*s", static_cast<unsigned>(off), static_cast<int>(n), body.data() + off);
  }
}

// Millisecond clock of the Lua time budget.
std::uint32_t lua_now_ms()
{
  return static_cast<std::uint32_t>(millis());
}

// Takes a free deferred slot for the answer of Vm job `job` (session of `req`) on the route of `ctx`; false when all
// are used: the answer is lost, logged, counted and noted on the dashboard (Z-864, audit A3-08). Grenton task.
bool defer_answer(const FrameContext &ctx, const proto::ReqMessage &req, std::uint32_t job)
{
  DeferredReq *free_slot = proto::deferred_free(std::span<DeferredReq>(script().block->deferred_req));
  if (proto::req_defer_step(free_slot != nullptr) == proto::ReqDefer::Defer)
  {
    free_slot->used = true;
    free_slot->job = job;
    free_slot->session = req.session;
    free_slot->route = ctx.route;
    return true;
  }
  Runtime &rt = runtime();
  log_rejected_req(req.body, "deferred req queue full", nullptr);
  if (rt.req_queue_full < UINT32_MAX)
  {
    ++rt.req_queue_full;
  }
  if (proto::req_note_changes_on_reject(rt.req_note, proto::kReqQueueFullDiag))
  {
    std::snprintf(rt.req_note, sizeof rt.req_note, "%s", proto::kReqQueueFullDiag);
    publish_status();
  }
  return false;
}

// Records a rejected evaluation: log, and the dashboard note when it changes. Grenton task.
void note_rejected(const proto::ReqMessage &req, const runtime::ReqReply &reply)
{
  Runtime &rt = runtime();
  // A compile or runtime error, or a result that does not fit, gets no answer (F-31).
  log_rejected_req(req.body, reply.diag, reply.detail);
  if (proto::req_note_changes_on_reject(rt.req_note, reply.diag))
  {
    std::snprintf(rt.req_note, sizeof rt.req_note, "%s", reply.diag);
    publish_status();
  }
}

// Runs the body in the Lua VM; true – rt.work->req_result holds the answer to send now, false – the
// answer is deferred or there is none. Grenton task.
bool evaluate(const FrameContext &ctx, const proto::ReqMessage &req)
{
  Runtime &rt = runtime();
  // F-34: the CLU rewrites the body (sender's address, frame session) before Lua runs it; a long result is cut.
  const std::string_view req_body = rewrite_body(ctx, req);
  const runtime::ReqReply reply = script().lua->eval(req_body, rt.work->req_result, sizeof rt.work->req_result,
                                                     lua_now_ms, cfg::kGrentonLuaSliceMs, req.session);
  const proto::ReqOutcome outcome =
      proto::req_outcome(reply.kind == runtime::ReqKind::Pending, reply.kind == runtime::ReqKind::Value);
  if (outcome == proto::ReqOutcome::Defer)
  {
    defer_answer(ctx, req, reply.job);
    return false;
  }
  if (outcome == proto::ReqOutcome::Reject)
  {
    note_rejected(req, reply);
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

// Builds resp: with rt.work->req_result and sends it sealed with the current key on the route of `ctx`; nothing
// when the frame does not fit or the route is the panel's own address. Grenton task.
void send_answer(const FrameContext &ctx, std::uint32_t session)
{
  send_resp(ctx.route, session, runtime().work->req_result);
}

} // namespace

// Log and dashboard note of a deferred evaluation that failed; the CLU sends nothing (F-31).  Grenton task.
void note_deferred_rejected(const runtime::ReqReply &reply)
{
  Runtime &rt = runtime();
  log_not_answered(reply.diag, reply.detail);
  if (proto::req_note_changes_on_reject(rt.req_note, reply.diag))
  {
    std::snprintf(rt.req_note, sizeof rt.req_note, "%s", reply.diag);
    publish_status();
  }
}

// Answers the deferred requests whose Lua evaluation finished: "resp" sealed with the current key on the route of the
// request (not to the panel's own address); then frees the entries whose req: the Vm no longer has.  Runs also
// without a UDP socket: TCP routes and the SmartPanel replies do not need it, send_route checks rt.udp_fd itself.
// Grenton task only.
void flush_finished_reqs()
{
  Runtime &rt = runtime();
  const ScriptState &s = script();
  if (s.lua == nullptr || rt.work == nullptr)
  {
    return;
  }
  std::uint32_t session = 0;
  runtime::ReqReply reply;
  const std::span<DeferredReq> table(s.block->deferred_req);
  while (s.lua->take_req(session, rt.work->req_text, sizeof rt.work->req_text, reply))
  {
    if constexpr (board::kFeatures.smartpanel)
    {
      if (panel_hooks::handle_reply(reply.job, rt.work->req_text, reply.kind))
      {
        continue;
      }
    }
    // The answer belongs to its own job, not to the first sender with the same session (Z-874 A3-09).
    DeferredReq *slot = proto::deferred_find(table, reply.job);
    if (slot == nullptr)
    {
      continue;
    }
    const DeferredReq pending = *slot;
    *slot = {};
    if (reply.kind != runtime::ReqKind::Value)
    {
      note_deferred_rejected(reply);
      continue;
    }
    note_req_answered();
    send_resp(pending.route, pending.session, rt.work->req_text);
  }
  // A sender whose req: job the Vm no longer knows would block its entry forever.
  proto::deferred_sweep(table, [&s](std::uint32_t job) { return s.lua->req_pending(job); });
}

} // namespace grenton::internal

namespace grenton::engine
{

// Handles one req: frame: drop, fixed answer without a VM, or Lua evaluation. Grenton task, from
// handle_frame().
void handle_req(const internal::FrameContext &ctx)
{
  using namespace internal;
  Runtime &rt = internal::runtime();
  const ScriptState &s = script();
  const std::optional<proto::ReqMessage> parsed = proto::parse_req(ctx.text);
  const bool lua_open = s.lua != nullptr && s.lua->opened();
  const proto::ReqRoute route = proto::route_req(parsed.has_value(), rt.scripts_loaded, rt.work != nullptr, lua_open,
                                                    lua_open && s.lua->ready());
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
  send_answer(ctx, parsed->session);
}

// Clears every deferred entry routed to TCP client `slot` (the client left; a new client in that slot must not get
// them); its finished answer is then dropped by flush_finished_reqs (no entry).  No-op without the Vm block.  Grenton
// task.
void forget_client(std::int8_t slot)
{
  using namespace internal;
  const ScriptState &s = script();
  if (s.block == nullptr)
  {
    return;
  }
  for (DeferredReq &entry : s.block->deferred_req)
  {
    if (entry.used && entry.route.kind == RouteKind::TcpIn && entry.route.slot == slot)
    {
      entry = {};
    }
  }
}

} // namespace grenton::engine
