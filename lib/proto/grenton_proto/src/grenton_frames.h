#pragma once

// UDP frames of port 1234 read and built like CLU 5.15.24 (docs/grenton.md F-12, F-16, D-08).
//
// Reading follows UDPs_NewMessage_unsafe (5.15.24 N:144365): the datagram is decrypted into a buffer of
// `len + kRawExtra` bytes that starts zeroed, so the decrypted text is always followed by NUL bytes. Every
// parser works on the C string of that buffer (the bytes up to the first NUL): an embedded NUL ends the
// frame, nothing is trimmed (no CR/LF or ';' stripping) and a field the CLU does not read may hold anything.
// Discovery and set_key read fixed offsets of the raw buffer (the 50-byte layout: 32 B, ':', 16 B IV, ':',
// type name), whatever the text says.
//
// Building is exact: what the CLU sends (session %08x, no CR/LF).
//
// Pure functions without allocation and without state: callable from any thread. Views returned in
// ReqMessage point into the caller's buffer and live as long as it. No factory constants here.

#include "grenton_crypto.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace grenton::proto
{

// The type name must be shorter than this (FUN_0008e47c copies it into a 40-byte buffer).
constexpr size_t kFrameTypeLimit = 40;
// Start of the type name in the discovery / set_key layout.
constexpr size_t kLayoutOffset = 50;
// Encrypted random block of OM at the start of a discovery request.
constexpr size_t kDiscoveryInner = 32;
// Start of the 16-byte IV in the discovery / set_key layout (after the 32-byte block and ':').
constexpr size_t kLayoutIvAt = kDiscoveryInner + 1;
// Start of the project key in req_set_key: 51 + strlen("req_set_key") (Crypt_HandleSetKeyReq, N:101184).
constexpr size_t kSetKeyKeyAt = 62;
// Zeroed bytes the CLU allocates after the decrypted text (`_mem_alloc_zero(len + 55)`, N:144365).
constexpr size_t kRawExtra = 55;
constexpr size_t kMacLen = 6;
// Longest dotted IPv4 text and its NUL ("255.255.255.255").
constexpr size_t kIpv4TextCap = 16;

enum class FrameType : uint8_t
{
  None = 0,
  Req,
  Resp,
  ReqDiscoveryClu,
  RespDiscoveryClu,
  ReqSetCluIp,
  RespSetCluIp,
  ReqSetKey,
  ReqStartFtp,
  ReqTftpStop,
  ReqReset,
  RespReset,
  ReqCheckAlive,
  RespCheckAlive,
  ReqRefreshModules,
  RespRefreshModules,
  ReqRefreshConfig,
  RespRefreshConfig,
  ReqDiagnosticRefresh,
  ReqCertGen,
  MonitorReqControl,
  ReqStartFwUpgrade,
  ReqFwUpgrade,
  ReqFwUpgradeStatus,
  ReqDiagnosticPack,
  ReqGenMeasurements,
  ReqReloadScripts,
  // req_get_measurementkey / resp_get_measurementkey: frame types 36/37 of CLU 5.15.24 (F-73).
  ReqGetMeasurementKey,
  RespGetMeasurementKey,
};

// Type of a frame and where its name starts (0, or kLayoutOffset for the discovery / set_key layout).
struct IdentifiedFrame
{
  FrameType type = FrameType::None;
  size_t offset = 0;
  // A known type the panel does not answer (A-21; req_reload_scripts, which OM sends instead of req_reset,
  // D-11). Kept apart from "unknown garbage" for the log.
  bool ignored = false;
};

// Fields of the discovery layout read from the raw buffer: OM's encrypted block and its IV.
struct DiscoveryFields
{
  uint8_t inner[kDiscoveryInner]{};
  uint8_t iv[kAesBlock]{};
};

// Fields of req_set_key read from the raw buffer: IV (bytes 33..48) and project key (bytes 62..77).
struct SetKeyFields
{
  uint8_t iv[kAesBlock]{};
  uint8_t key[kAesBlock]{};
};

// req_set_clu_ip as FUN_0008e622 reads it (type 8): serial number, address and gateway as numbers in host
// order. A number sscanf could not read is 0 (I-18).
struct SetCluIpRequest
{
  uint32_t sn = 0;
  uint32_t ip = 0;
  uint32_t gateway = 0;
};

struct SessionRequest
{
  uint32_t session = 0;
};

// req: / resp: fields; the views point into the parsed text (no copy of the Lua body).
struct ReqMessage
{
  std::string_view address;
  uint32_t session = 0;
  std::string_view body;
};

// The C string of `raw`: its bytes up to the first NUL (all of them when there is none).
std::string_view c_string(std::span<const uint8_t> raw);

// `%8x` of the CLU's MQX sscanf (`_io_scanline`, N:102266): leading spaces and tabs skipped, an optional
// "0x"/"0X" counted in the width of 8, then hex digits up to that width (at least one, no sign). nullopt when
// no digit is read.
std::optional<uint32_t> scan_hex8(std::string_view text);

// Type of a decrypted frame like FUN_0008e47c (N:101703): the name starts at kLayoutOffset when raw[32] and
// raw[49] are ':' and raw[50] is 'r', else at 0; it ends at ':', CR, LF or the end of the C string; a byte
// below 0x20 or above 0x7e before that, or a name of kFrameTypeLimit characters or more, is no type. nullopt
// for an unknown name.
std::optional<IdentifiedFrame> identify_frame(std::span<const uint8_t> raw);

// Discovery fields at fixed offsets of `raw` (bytes 0..31 and 33..48); bytes past the end of `raw` read as 0
// (the CLU buffer is zero-extended).
DiscoveryFields discovery_fields(std::span<const uint8_t> raw);

// set_key fields at fixed offsets of `raw` (33..48 and 62..77); bytes past the end of `raw` read as 0 (I-17).
SetKeyFields set_key_fields(std::span<const uint8_t> raw);

// req:/resp: like Prot_ReadSessionID + Prot_ReadDataPtr (N:101760): the session is `%8x` of the text between
// the 2nd and 3rd ':' (at most 16 characters), the body everything after the 3rd ':' (may be empty, not
// trimmed), the address the text between the 1st and 2nd ':' (may be empty). nullopt without a 3rd ':' or
// without a hex digit in the session field.
std::optional<ReqMessage> parse_req(std::string_view text);

// Session of req_check_alive, req_diagnostic_refresh and req_get_measurementkey (and req_diagnostic_pack):
// `_Prot_jump_over_separators(text, 2)` then `%8x`. nullopt without a 2nd ':' (the CLU then scans flash
// address 0, which holds no hex digit, Z-214) or without a hex digit there.
std::optional<SessionRequest> parse_session_field3(std::string_view text);

// req_set_clu_ip like FUN_0008e622 type 8: after the first ':' `%x` (serial number), after the next ':'
// "%ld.%ld.%ld.%ld" (value a<<24 + b<<16 + c<<8 + d without range checks, so an octet over 255 carries into
// the next one), after an optional third ':' the gateway the same way (0 without it). nullopt when the first or
// the second ':' is missing.
std::optional<SetCluIpRequest> parse_set_clu_ip(std::string_view text);

// Writes `ip` (host order) as a dotted text with NUL into `out` of kIpv4TextCap bytes.
void format_ipv4(uint32_t ip, char (&out)[kIpv4TextCap]);

// Builders of the answers: exactly the CLU text (F-16), no CR/LF. nullopt for a too small buffer or wrong field
// lengths; on nullopt the output buffer is untouched.
std::optional<size_t> build_discovery_response(std::span<const uint8_t> proof, std::span<const uint8_t> device_iv,
                                               uint32_t sn, std::span<const uint8_t> mac, std::span<uint8_t> out);
// Length of the frame build_resp writes: "resp:" + ip + ":" + 8-digit session + ":" + result.
constexpr size_t resp_frame_size(size_t ip_len, size_t result_len)
{
  return 5 + ip_len + 1 + 8 + 1 + result_len;
}
std::optional<size_t> build_resp(std::string_view ip, uint32_t session, std::string_view result,
                                 std::span<uint8_t> out);
std::optional<size_t> build_resp_set_clu_ip(uint32_t sn, std::string_view ip, std::span<uint8_t> out);

} // namespace grenton::proto
