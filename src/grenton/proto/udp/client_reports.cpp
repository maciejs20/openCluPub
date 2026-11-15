// Client reports of either engine (clientRegister, F-34, Z-13): one report as a "resp" frame with session 0 sealed
// with the current key to the client address (cluSendResponse -> UDPs_SendResp); a client at the panel's own address
// gets nothing (rule of UDPs_SendResp).  The frame buffers grow to the longest report sent so far and are kept.
// Grenton task only.

#include "grenton/internal/runtime.h"

#include <arpa/inet.h>

#include <cstring>
#include <optional>
#include <span>

#include "grenton_frames.h"

#include "core/psram.h"

namespace grenton::internal
{

namespace
{

// Makes `buf` hold at least `need` bytes, growing it (psram::reallocate: PSRAM first, internal RAM without PSRAM);
// the block is kept for the next report, so a steady report size allocates nothing.  False without memory (the old
// block stays).
bool grow_frame(std::uint8_t *&buf, std::size_t &cap, std::size_t need)
{
  if (need <= cap)
  {
    return true;
  }
  void *grown = psram::reallocate(buf, need);
  if (grown == nullptr)
  {
    return false;
  }
  buf = static_cast<std::uint8_t *>(grown);
  cap = need;
  return true;
}

} // namespace

// The route to ip:port, the frame blocks sized by the report (resp: frame and its PKCS#7 ciphertext), the frame
// built and sent; a bad address is skipped, a report without memory for its frame is counted for the dashboard.
void send_client_report(const char *ip, std::uint16_t port, std::string_view text)
{
  Runtime &rt = runtime();
  if (rt.work == nullptr || rt.keys == nullptr)
  {
    return;
  }
  Route route{};
  route.peer.sin_family = AF_INET;
  route.peer.sin_port = htons(port);
  if (inet_aton(ip, &route.peer.sin_addr) == 0)
  {
    return;
  }
  const std::size_t plain_need = proto::resp_frame_size(std::strlen(rt.ip), text.size());
  if (!grow_frame(rt.work->report_plain, rt.work->report_plain_cap, plain_need) ||
      !grow_frame(rt.work->report_cipher, rt.work->report_cipher_cap, proto::sealed_size(plain_need)))
  {
    rt.work->client_report_no_memory += 1;
    return;
  }
  const std::optional<std::size_t> built =
      proto::build_resp(rt.ip, 0, text, std::span<std::uint8_t>(rt.work->report_plain, rt.work->report_plain_cap));
  if (built)
  {
    send_resp_bytes(route, std::span<const std::uint8_t>(rt.work->report_plain, *built), rt.work->report_cipher,
                    rt.work->report_cipher_cap);
  }
}

} // namespace grenton::internal
