// Handlers of the Grenton frames that find the panel and set its key (grenton task only, called by
// handle_frame()): req_discovery_clu and req_refresh_modules arm delayed answers (deferred_replies.cpp) to the
// shared control target, req_set_key answers at once.

#include "grenton/internal/runtime.h"

#include <Arduino.h>

#include "core/log.h"
#include "grenton/proto/udp/frame_handlers.h"
#include "udp_dispatch.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";
} // namespace

// Crypt_HandleDiscoveryReq at request time (IV buffer, proof, discovery IV), then the answer is armed for the CLU
// delay to the sender, which becomes the control target.  Silence only when the random source fails.  Grenton
// task, from handle_frame().
void handle_discovery(const FrameContext &ctx)
{
  Runtime &rt = runtime();
  rt.control_peer = ctx.route.peer;
  if (!rt.keys->on_discovery_request(rt.aes, ctx.raw))
  {
    LOGW(kTag, "discovery silence: no random IV");
    return;
  }
  // F-13: one pending answer; a newer request re-arms it with its own delay.
  const std::uint32_t delay_ms = proto::discovery_delay_ms(millis() % 1000u);
  rt.pending.send_at = millis() + delay_ms;
  rt.pending.armed = true;
  LOGT(kTag, "discovery reply in %lu ms", static_cast<unsigned long>(delay_ms));
}

// Crypt_HandleSetKeyReq + Crypt_SetCurrentKey(2): always takes the bytes and answers resp:OK sealed with the key and
// IV after the change.  Grenton task, from handle_frame().
void handle_set_key(const FrameContext &ctx)
{
  Runtime &rt = runtime();
  rt.keys->set_key(ctx.raw);
  LOGT(kTag, "set_key ok, key %u", static_cast<unsigned>(rt.keys->current_key()));
  send_frame(ctx.route, "resp:OK");
  publish_status();
}

// Arms resp_refresh_modules; the sender becomes the control target.  Grenton task, from handle_frame().
void handle_refresh_modules(const FrameContext &ctx)
{
  Runtime &rt = runtime();
  // F-09b: the CLU answers from its loop after the discovery delay formula (useful-source.c:11146);
  // a newer request restarts the countdown.
  const std::uint32_t delay_ms = proto::discovery_delay_ms(millis() % 1000u);
  rt.control_peer = ctx.route.peer;
  rt.refresh_modules.arm(delay_ms, millis());
  LOGT(kTag, "refresh_modules reply in %lu ms", static_cast<unsigned long>(delay_ms));
}

} // namespace grenton::internal
