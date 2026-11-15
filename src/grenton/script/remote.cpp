// Remote CLU side of the Lua engine (src/grenton/script/, built only with Lua): the resp: answer of a remote call
// handed to the Vm call waiting on its session, the MeasurementKey of the CLU object and the QoS peers of the RemoteClu
// objects (lib/clu/clu_objects).  Grenton task only.

#include "grenton/script/script.h"

#include <optional>

#include "clu/clu.h"
#include "remote/remote.h"

#include "grenton/proto/udp/frame_handlers.h"
#include "udp_dispatch.h"

namespace grenton::engine
{

// Hands a parsed resp to the Lua VM waiting on its session after the CLU body rewrites (they run on req: and resp:
// alike, N:144700); a bad frame or no VM is dropped.  Grenton task, from handle_frame().
void handle_resp(const internal::FrameContext &ctx)
{
  using namespace internal;
  const ScriptState &s = script();
  const std::optional<proto::ReqMessage> parsed = proto::parse_req(ctx.text);
  if (!parsed || s.lua == nullptr)
  {
    return;
  }
  s.lua->deliver_remote(parsed->session, rewrite_body(ctx, *parsed));
}

// The MeasurementKey feature of the CLU object (CLU:set(34, ...)); "" while none is set.
const char *measurement_key()
{
  return clu_objects::clu::measurement_key();
}

// Count of the QoS peer list of the running script.
std::size_t qos_peer_count()
{
  return clu_objects::remote::qos_peer_count();
}

// Address (host order) of entry `index` of the QoS peer list; 0 past the end.
std::uint32_t qos_peer(std::size_t index)
{
  return clu_objects::remote::qos_peer(index);
}

} // namespace grenton::engine
