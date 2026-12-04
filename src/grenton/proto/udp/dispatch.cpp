// Entry of the Grenton frames (grenton task only), UDP port 1234 and the TCP channel 2001: opens a frame with the
// current key like UDPs_NewMessage of the CLU (Grenton key retry for discovery), drops what the gate refuses and
// hands the frame to the handler of its kind (frame_handlers.h) through a frame kind to handler table; an opened frame
// is printed to the port 24 session with `msg_debug on`.

#include "grenton/internal/runtime.h"

#include <lwip/inet.h>

#include <span>
#include <string_view>

#include "core/log.h"
#include "grenton/proto/telnet/telnet_shell_server.h"
#include "grenton/proto/udp/frame_handlers.h"
#include "udp_dispatch.h"

namespace grenton::internal
{
namespace
{
constexpr const char *kTag = "clu";

using Handler = void (*)(const FrameContext &);

// Handler per proto::FrameHandler value; nullptr (None) drops the frame silently.
constexpr Handler kHandlers[static_cast<std::size_t>(proto::FrameHandler::Count)] = {
    nullptr,                   // None
    engine::handle_resp,       // Resp
    handle_discovery,          // Discovery
    handle_set_clu_ip,         // SetCluIp
    handle_set_key,            // SetKey
    handle_start_ftp,          // StartFtp
    handle_tftp_stop,          // TftpStop
    handle_reset,              // Reset
    handle_refresh_modules,    // RefreshModules
    handle_refresh_config,     // RefreshConfig
    handle_diagnostic_refresh, // DiagnosticRefresh
    handle_check_alive,        // CheckAlive
    engine::handle_req,        // Req
    handle_measurement_key,    // MeasurementKey
    handle_diagnostic_pack,    // DiagnosticPack
};

// Logs why an opened frame is dropped by the gate (rejected by the key phase or ignored); returns
// true when it is dropped. Grenton task.
bool dropped_after_open(proto::FrameGate fate, proto::FrameType type, std::string_view why)
{
  if (fate == proto::FrameGate::Rejected)
  {
    LOGT(kTag, "%s rejected (%.*s)", proto::frame_label(type), static_cast<int>(why.size()), why.data());
    return true;
  }
  if (fate == proto::FrameGate::Ignored)
  {
    LOGT(kTag, "%s ignored", proto::frame_label(type));
    return true;
  }
  return false;
}

// Records the gate result `fate` of a frame from `route` in the drop counters (Z-864, audit A3-02): a dropped frame
// counts and logs the first of its burst with the sender and extends the time-windowed burst of the fault
// clu.framesRejected (Z-1027), a handled frame ends every burst (logged once).  Grenton
// task, with the workspace present.
void count_drop(proto::FrameGate fate, const Route &route)
{
  Workspace &w = *runtime().work;
  const proto::FrameDrop drop = proto::frame_drop_counter(fate);
  char from[INET_ADDRSTRLEN] = {};
  if (drop != proto::FrameDrop::None)
  {
    w.frames_refused_from = route.peer.sin_addr.s_addr;
    const bool not_opened = drop == proto::FrameDrop::NotOpened;
    task_loop::SendFailures &f = not_opened ? w.frames_not_opened : w.frames_rejected;
    w.frames_drop_burst.on_drop(millis());
    if (f.on_send(false) == task_loop::SendNote::FirstFailure)
    {
      inet_ntoa_r(route.peer.sin_addr, from, sizeof from);
      LOGW(kTag, "frames from %s %s", from, not_opened ? "not opened (another key?)" : "rejected by the key phase");
    }
    return;
  }
  if (fate != proto::FrameGate::Handle)
  {
    return;
  }
  w.frames_drop_burst.on_handled();
  task_loop::SendFailures *all[] = {&w.frames_not_opened, &w.frames_rejected};
  for (task_loop::SendFailures *f : all)
  {
    if (f->on_send(true) == task_loop::SendNote::Recovered)
    {
      inet_ntoa_r(route.peer.sin_addr, from, sizeof from);
      LOGI(kTag, "frames handled again (from %s) after %lu dropped", from, static_cast<unsigned long>(f->burst()));
    }
  }
}

// msg_debug of a received frame: the buffer of its first decryption (proto::PlainHook).  Grenton task.
void debug_received(void *, std::span<const std::uint8_t> plain)
{
  // The port 24 console exists only with Lua (scripts/build/features.py "lua").
  if constexpr (board::kFeatures.lua)
  {
    telnet_shell_frame_debug(false, plain.data(), plain.size());
  }
}

} // namespace

// Opens and handles one frame received on `route` in the buffers `buf` (grenton task).
void handle_frame(const Route &route, const std::uint8_t *cipher, std::size_t cipher_len, const FrameBuffers &buf)
{
  Runtime &rt = runtime();
  proto::GateInput gate;
  gate.enabled = rt.enabled;
  gate.has_keys = rt.keys != nullptr;
  gate.has_workspace = rt.work != nullptr;
  // Stage 1: integration and workspace, before any decryption.
  const proto::FrameGate early = proto::gate_frame(gate);
  if (early == proto::FrameGate::IntegrationOff)
  {
    LOGT(kTag, "frame %u B ignored, integration off", static_cast<unsigned>(cipher_len));
    return;
  }
  if (early == proto::FrameGate::NoWorkspace)
  {
    return;
  }
  // Stage 2: decryption with the current key (UDPs_NewMessage_unsafe, N:144365); msg_debug prints the buffer of
  // that first decryption as it is, before the type is read (also a frame that opens nothing).
  const proto::OpenResult opened =
      rt.keys->open_frame(rt.aes, std::span<const std::uint8_t>(cipher, cipher_len),
                          std::span<std::uint8_t>(buf.plain, buf.plain_cap),
                          proto::PlainHook{&debug_received, nullptr});
  gate.opened = opened.status == proto::OpenStatus::Opened;
  if (!gate.opened)
  {
    LOGT(kTag, "frame %u B not opened (%u)", static_cast<unsigned>(cipher_len), static_cast<unsigned>(opened.status));
    count_drop(proto::FrameGate::NotOpened, route);
    return;
  }
  // Stage 3: the phase may forbid the kind; the parser may mark it ignored.
  const std::string_view why = rt.keys->reject_reason(opened.frame.type);
  gate.rejected = !why.empty();
  gate.ignored = opened.frame.ignored;
  const proto::FrameGate fate = proto::gate_frame(gate);
  count_drop(fate, route);
  if (dropped_after_open(fate, opened.frame.type, why))
  {
    return;
  }
  const auto raw = std::span<const std::uint8_t>(buf.plain, opened.raw_size);
  LOGT(kTag, "%s %s %u B", route.kind == RouteKind::Udp ? "udp" : "tcp", proto::frame_label(opened.frame.type),
       static_cast<unsigned>(cipher_len));
  // Stage 4: the handler of the kind.
  const Handler handler = kHandlers[static_cast<std::size_t>(proto::handler_for(opened.frame.type))];
  if (handler == nullptr)
  {
    return;
  }
  const FrameContext ctx{route, raw, proto::c_string(raw), cipher_len, buf.sub, buf.sub_tmp, buf.sub_cap};
  handler(ctx);
}

// Opens and handles one datagram received from `from` in a block of this frame only, like a TCP frame (Z-515: no
// workspace buffers): the zero-extended plaintext (cipher length + proto::kRawExtra, the CLU receive buffer) and the
// two req:/resp: rewrite buffers of the CLU size for this frame (cipher length + 80, F-34).  Without a block the frame
// is dropped and counted (take_frame_block).  Grenton task.
void handle_udp(const std::uint8_t *cipher, std::size_t cipher_len, const sockaddr_in &from)
{
  const std::size_t plain_cap = cipher_len + proto::kRawExtra;
  const std::size_t sub_cap = proto::req_body_buffer(cipher_len);
  const psram::Array<std::uint8_t> block(take_frame_block(plain_cap + 2 * sub_cap, "a received frame"));
  if (!block)
  {
    return;
  }
  FrameBuffers buf;
  buf.plain = block.get();
  buf.plain_cap = plain_cap;
  buf.sub = reinterpret_cast<char *>(buf.plain + plain_cap);
  buf.sub_cap = sub_cap;
  buf.sub_tmp = buf.sub + sub_cap;
  Route route;
  route.kind = RouteKind::Udp;
  route.peer = from;
  handle_frame(route, cipher, cipher_len, buf);
}

} // namespace grenton::internal
