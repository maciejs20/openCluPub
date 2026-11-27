#pragma once

// Handlers of the Grenton frame kinds (UDP port 1234 and the TCP channel 2001), one per kind, called by
// handle_frame() through its frame kind → handler table after the frame was opened and accepted. Private to
// src/grenton/proto/; the rest of the module uses handle_udp() / handle_frame() from grenton/internal/runtime.h.
// Threads: grenton task only (they use the runtime state, the engine and the sockets without locks). Invariant:
// rt.keys and rt.work are non-null when a handler runs (handle_frame checks them). Answers are sealed with the
// current key and IV at send time (send_frame) and go back on the route of the frame, like UDPs_WrapCryptedSend of
// the CLU.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "grenton/internal/runtime.h"

namespace grenton::internal
{

// One opened frame: where it came from, the zero-extended decrypted buffer, its C string (what every parser reads),
// the length of the received ciphertext (the CLU sizes its body rewrites by it) and the two body rewrite buffers of
// `sub_cap` bytes each.
struct FrameContext
{
  const Route &route;
  std::span<const std::uint8_t> raw;
  std::string_view text;
  std::size_t cipher_len;
  char *sub;
  char *sub_tmp;
  std::size_t sub_cap;
};

// req_refresh_config: arms the answer with openClu's address and session 0, sent 1500 ms later (session_frames.cpp).
void handle_refresh_config(const FrameContext &ctx);
// req_diagnostic_refresh: answers SUCCESS for the session (session_frames.cpp).
void handle_diagnostic_refresh(const FrameContext &ctx);
// req_check_alive: answers with the session (session_frames.cpp).
void handle_check_alive(const FrameContext &ctx);
// req_get_measurementkey: answers the CLU MeasurementKey or nil for the session (session_frames.cpp).
// req_diagnostic_pack: answered with an empty body on an accepted TCP connection only (session_frames.cpp).
void handle_measurement_key(const FrameContext &ctx);
void handle_diagnostic_pack(const FrameContext &ctx);
// req_discovery_clu: prepares the proof and arms the delayed discovery answer (key_frames.cpp).
void handle_discovery(const FrameContext &ctx);
// req_set_key: takes the IV and project key bytes and answers resp:OK (key_frames.cpp).
void handle_set_key(const FrameContext &ctx);
// req_refresh_modules: arms the delayed resp_refresh_modules (key_frames.cpp).
void handle_refresh_modules(const FrameContext &ctx);
// req_start_ftp: stores the project key and starts the TFTP server (tftp_frames.cpp).
void handle_start_ftp(const FrameContext &ctx);
// req_tftp_stop: stops the TFTP server; resp:OK, or resp:ERROR when it was not running (tftp_frames.cpp).
void handle_tftp_stop(const FrameContext &ctx);
// req_reset: keys back to the boot state, scripts reloaded, resp_reset to the sender (tftp_frames.cpp).
void handle_reset(const FrameContext &ctx);
// req_set_clu_ip: applies or rejects OM's address and answers (set_clu_ip.cpp).
void handle_set_clu_ip(const FrameContext &ctx);
// The four CLU body rewrites (client_source.h) of a req:/resp: frame of `ctx` into the workspace; `msg.body` when
// none matched (session_frames.cpp).  The req: and resp: frames themselves go to the engine (grenton/engine.h
// handle_req, handle_resp).
std::string_view rewrite_body(const FrameContext &ctx, const proto::ReqMessage &msg);

} // namespace grenton::internal
