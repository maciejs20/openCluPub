// UDP frames of port 1234 (grenton_frames.h, F-12, F-16, D-08): type identification and field parsing with
// the C-string rules of CLU 5.15.24 (FUN_0008e47c, FUN_0008e622, MQX sscanf) and exact builders of the
// answers. Pure functions, no allocation.

#include "grenton_frames.h"

#include <cstdio>
#include <cstring>

namespace grenton::proto
{
namespace
{

struct TypeName
{
  std::string_view name;
  FrameType type;
  bool ignored;
};

// Type names the panel knows (a subset of the 38 names of the CLU table DAT_0008e880); `ignored` marks the
// known types the panel does not answer (A-21, D-11); req_diagnostic_pack is answered on a TCP connection only
// (0.2.25), so its handler drops it over UDP. req_reload_scripts is ignored: OM sends it instead of
// req_reset (P-13).
constexpr TypeName kTypes[] = {
    {"req", FrameType::Req, false},
    {"resp", FrameType::Resp, false},
    {"req_discovery_clu", FrameType::ReqDiscoveryClu, false},
    {"resp_discovery_clu", FrameType::RespDiscoveryClu, false},
    {"req_set_clu_ip", FrameType::ReqSetCluIp, false},
    {"resp_set_clu_ip", FrameType::RespSetCluIp, false},
    {"req_set_key", FrameType::ReqSetKey, false},
    {"req_start_ftp", FrameType::ReqStartFtp, false},
    {"req_tftp_stop", FrameType::ReqTftpStop, false},
    {"req_reset", FrameType::ReqReset, false},
    {"resp_reset", FrameType::RespReset, false},
    {"req_check_alive", FrameType::ReqCheckAlive, false},
    {"resp_check_alive", FrameType::RespCheckAlive, false},
    {"req_refresh_modules", FrameType::ReqRefreshModules, false},
    {"resp_refresh_modules", FrameType::RespRefreshModules, false},
    {"req_refresh_config", FrameType::ReqRefreshConfig, false},
    {"resp_refresh_config", FrameType::RespRefreshConfig, false},
    {"req_diagnostic_refresh", FrameType::ReqDiagnosticRefresh, false},
    {"req_cert_gen", FrameType::ReqCertGen, true},
    {"monitor_req_control", FrameType::MonitorReqControl, true},
    {"req_start_fw_upgrade", FrameType::ReqStartFwUpgrade, true},
    {"req_fw_upgrade", FrameType::ReqFwUpgrade, true},
    {"req_fw_upgrade_status", FrameType::ReqFwUpgradeStatus, true},
    {"req_diagnostic_pack", FrameType::ReqDiagnosticPack, false},
    {"req_gen_measurements", FrameType::ReqGenMeasurements, true},
    {"req_reload_scripts", FrameType::ReqReloadScripts, true},
    {"req_get_measurementkey", FrameType::ReqGetMeasurementKey, false},
    {"resp_get_measurementkey", FrameType::RespGetMeasurementKey, false},
};

constexpr char kHex[] = "0123456789abcdef";
// Byte positions of the discovery / set_key layout: 32 B | ':' | 16 B IV | ':' | type name at kLayoutOffset.
constexpr size_t kInnerColon = kDiscoveryInner;
constexpr size_t kTypeColon = kDiscoveryInner + 1 + kAesBlock;
static_assert(kTypeColon + 1 == kLayoutOffset);
static_assert(kSetKeyKeyAt == kLayoutOffset + std::string_view("req_set_key:").size());
// `%8x` width of the session fields (Prot_ReadSessionID, DAT_0008e86c).
constexpr size_t kSessionWidth = 8;
// Characters Prot_ReadSessionID copies from the session field (`_Prot_get_string_before_separator(.., 16)`).
constexpr size_t kSessionFieldCap = 16;

// Entry of kTypes with this frame type name, or nullptr for an unknown name.
const TypeName *find_type(std::string_view name)
{
  for (const TypeName &entry : kTypes)
  {
    if (entry.name == name)
    {
      return &entry;
    }
  }
  return nullptr;
}

// Byte `at` of `raw`, 0 past its end (the CLU buffer is zero-extended by kRawExtra bytes).
uint8_t byte_at(std::span<const uint8_t> raw, size_t at)
{
  return at < raw.size() ? raw[at] : 0;
}

// Copies `n` bytes of `raw` from `at` into `dest`, zeros past the end of `raw`.
void copy_fixed(std::span<const uint8_t> raw, size_t at, uint8_t *dest, size_t n)
{
  for (size_t i = 0; i < n; ++i)
  {
    dest[i] = byte_at(raw, at + i);
  }
}

// Value of a hex digit, or -1.
int hex_digit(char ch)
{
  if (ch >= '0' && ch <= '9')
  {
    return ch - '0';
  }
  if (ch >= 'a' && ch <= 'f')
  {
    return ch - 'a' + 10;
  }
  if (ch >= 'A' && ch <= 'F')
  {
    return ch - 'A' + 10;
  }
  return -1;
}

// Skips the spaces and tabs MQX `_io_scanline` skips before a number.
std::string_view skip_blanks(std::string_view text)
{
  size_t at = 0;
  while (at < text.size() && (text[at] == ' ' || text[at] == '\t'))
  {
    ++at;
  }
  return text.substr(at);
}

// `%x` with a field width (SIZE_MAX = none): optional 0x/0X inside the width, then hex digits up to it; the
// value keeps the low 32 bits. Advances `text` past what was read. nullopt when no digit was read.
std::optional<uint32_t> scan_hex(std::string_view &text, size_t width)
{
  text = skip_blanks(text);
  size_t used = 0;
  if (width >= 2 && text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
  {
    used = 2;
  }
  uint32_t value = 0;
  size_t digits = 0;
  while (used < text.size() && used < width && hex_digit(text[used]) >= 0)
  {
    value = (value << 4) | static_cast<uint32_t>(hex_digit(text[used]));
    ++used;
    ++digits;
  }
  if (digits == 0)
  {
    return std::nullopt;
  }
  text = text.substr(used);
  return value;
}

// `%ld`: blanks, an optional sign, then decimal digits (at least one); the value wraps like the CLU's 32-bit
// arithmetic. Advances `text` past what was read. nullopt when no digit was read.
std::optional<uint32_t> scan_long(std::string_view &text)
{
  std::string_view rest = skip_blanks(text);
  bool negative = false;
  if (!rest.empty() && (rest[0] == '-' || rest[0] == '+'))
  {
    negative = rest[0] == '-';
    rest.remove_prefix(1);
  }
  uint32_t value = 0;
  size_t digits = 0;
  while (digits < rest.size() && rest[digits] >= '0' && rest[digits] <= '9')
  {
    value = value * 10u + static_cast<uint32_t>(rest[digits] - '0');
    ++digits;
  }
  if (digits == 0)
  {
    return std::nullopt;
  }
  text = rest.substr(digits);
  return negative ? 0u - value : value;
}

// "%ld.%ld.%ld.%ld" as sscanf reads it: stops at the first number or '.' that does not match; numbers not read
// stay 0 (I-18). Returns a<<24 + b<<16 + c<<8 + d with carry between octets (FUN_0008e622 type 8).
uint32_t scan_dotted(std::string_view text)
{
  uint32_t parts[4] = {0, 0, 0, 0};
  for (size_t i = 0; i < 4; ++i)
  {
    if (i > 0)
    {
      if (text.empty() || text[0] != '.')
      {
        break;
      }
      text.remove_prefix(1);
    }
    const std::optional<uint32_t> number = scan_long(text);
    if (!number)
    {
      break;
    }
    parts[i] = *number;
  }
  return (parts[0] << 24) + (parts[1] << 16) + (parts[2] << 8) + parts[3];
}

// Text after the `count`-th ':' like `_Prot_jump_over_separators` (N:101502); nullopt when there are fewer.
std::optional<std::string_view> after_separators(std::string_view text, size_t count)
{
  for (size_t i = 0; i < count; ++i)
  {
    const size_t colon = text.find(':');
    if (colon == std::string_view::npos)
    {
      return std::nullopt;
    }
    text = text.substr(colon + 1);
  }
  return text;
}

// Writes `value` as eight lower-case hex digits (no NUL), as the CLU prints %08x.
void format_hex8(uint32_t value, char out[8])
{
  for (int shift = 28; shift >= 0; shift -= 4)
  {
    *out++ = kHex[(value >> shift) & 0x0f];
  }
}

// Writes the MAC as twelve lower-case hex digits without separators (no NUL).
void format_mac(std::span<const uint8_t, kMacLen> mac, char out[kMacLen * 2])
{
  for (size_t i = 0; i < kMacLen; ++i)
  {
    out[i * 2] = kHex[mac[i] >> 4];
    out[i * 2 + 1] = kHex[mac[i] & 0x0f];
  }
}

// True when the two byte ranges share at least one byte (empty or null ranges never overlap).
bool ranges_overlap(const void *a, size_t a_len, const void *b, size_t b_len)
{
  if (a == nullptr || b == nullptr || a_len == 0 || b_len == 0)
  {
    return false;
  }
  const auto a0 = reinterpret_cast<uintptr_t>(a);
  const auto b0 = reinterpret_cast<uintptr_t>(b);
  return a0 < b0 + b_len && b0 < a0 + a_len;
}

// Appends `n` bytes at `used`; false (nothing written) when they do not fit in `cap`.
bool append_bytes(uint8_t *dest, size_t cap, size_t &used, const void *src, size_t n)
{
  if (n > cap - used)
  {
    return false;
  }
  if (n != 0)
  {
    std::memcpy(dest + used, src, n);
  }
  used += n;
  return true;
}

// Appends the bytes of `text` like append_bytes().
bool append_view(uint8_t *dest, size_t cap, size_t &used, std::string_view text)
{
  return append_bytes(dest, cap, used, text.data(), text.size());
}

template <typename Write>
// Runs `write` only when `out` holds `need` bytes and returns that length when the writer produced exactly it;
// nullopt leaves a too short buffer untouched (the size is checked before anything is written).
std::optional<size_t> write_exact(std::span<uint8_t> out, size_t need, Write &&write)
{
  if (out.size() < need)
  {
    return std::nullopt;
  }
  size_t used = 0;
  if (!write(out.data(), out.size(), used) || used != need)
  {
    return std::nullopt;
  }
  return used;
}

// Length of a frame made of `prefix`, `ip` and `suffix`.
size_t resp_with_ip_size(std::string_view prefix, std::string_view ip, std::string_view suffix)
{
  return prefix.size() + ip.size() + suffix.size();
}

} // namespace

// Bytes up to the first NUL.
std::string_view c_string(std::span<const uint8_t> raw)
{
  size_t end = 0;
  while (end < raw.size() && raw[end] != 0)
  {
    ++end;
  }
  return {reinterpret_cast<const char *>(raw.data()), end};
}

// `%8x` of the session fields.
std::optional<uint32_t> scan_hex8(std::string_view text)
{
  return scan_hex(text, kSessionWidth);
}

// FUN_0008e47c + Prot_MessageIsEncrypted: layout offset, printable name up to ':' / CR / LF / NUL, table lookup.
std::optional<IdentifiedFrame> identify_frame(std::span<const uint8_t> raw)
{
  size_t offset = 0;
  if (byte_at(raw, kInnerColon) == ':' && byte_at(raw, kTypeColon) == ':' && byte_at(raw, kLayoutOffset) == 'r')
  {
    offset = kLayoutOffset;
  }
  const std::string_view text = c_string(raw.subspan(offset < raw.size() ? offset : raw.size()));
  size_t end = 0;
  for (; end < text.size(); ++end)
  {
    const auto byte = static_cast<uint8_t>(text[end]);
    if (byte == ':' || byte == '\r' || byte == '\n')
    {
      break;
    }
    if (byte < 0x20 || byte > 0x7e)
    {
      return std::nullopt;
    }
  }
  if (end >= kFrameTypeLimit)
  {
    return std::nullopt;
  }
  const TypeName *entry = find_type(text.substr(0, end));
  if (entry == nullptr)
  {
    return std::nullopt;
  }
  return IdentifiedFrame{entry->type, offset, entry->ignored};
}

// Bytes 0..31 and 33..48 (Crypt_HandleDiscoveryReq reads them without checking the layout).
DiscoveryFields discovery_fields(std::span<const uint8_t> raw)
{
  DiscoveryFields out;
  copy_fixed(raw, 0, out.inner, kDiscoveryInner);
  copy_fixed(raw, kLayoutIvAt, out.iv, kAesBlock);
  return out;
}

// Bytes 33..48 and 62..77 (Crypt_HandleSetKeyReq reads them without checking the layout).
SetKeyFields set_key_fields(std::span<const uint8_t> raw)
{
  SetKeyFields out;
  copy_fixed(raw, kLayoutIvAt, out.iv, kAesBlock);
  copy_fixed(raw, kSetKeyKeyAt, out.key, kAesBlock);
  return out;
}

// Prot_ReadSessionID + Prot_ReadDataPtr on the C string.
std::optional<ReqMessage> parse_req(std::string_view text)
{
  const std::optional<std::string_view> field2 = after_separators(text, 1);
  const std::optional<std::string_view> field3 = after_separators(text, 2);
  const std::optional<std::string_view> body = after_separators(text, 3);
  if (!field2 || !field3 || !body)
  {
    return std::nullopt;
  }
  // The session field ends at the 3rd ':'; the CLU copies at most 16 characters of it.
  std::string_view session_text = field3->substr(0, field3->find(':'));
  session_text = session_text.substr(0, kSessionFieldCap);
  const std::optional<uint32_t> session = scan_hex8(session_text);
  if (!session)
  {
    return std::nullopt;
  }
  return ReqMessage{field2->substr(0, field2->find(':')), *session, *body};
}

// `_Prot_jump_over_separators(text, 2)` + `%8x`.
std::optional<SessionRequest> parse_session_field3(std::string_view text)
{
  const std::optional<std::string_view> field3 = after_separators(text, 2);
  if (!field3)
  {
    return std::nullopt;
  }
  const std::optional<uint32_t> session = scan_hex8(*field3);
  if (!session)
  {
    return std::nullopt;
  }
  return SessionRequest{*session};
}

// FUN_0008e622 type 8: SN after the 1st ':', address after the 2nd, optional gateway after the 3rd.
std::optional<SetCluIpRequest> parse_set_clu_ip(std::string_view text)
{
  std::optional<std::string_view> rest = after_separators(text, 1);
  if (!rest)
  {
    return std::nullopt;
  }
  SetCluIpRequest out;
  // The CLU does not check the result of this sscanf (I-18: an unread number is 0 on the panel).
  std::string_view sn_text = *rest;
  out.sn = scan_hex(sn_text, SIZE_MAX).value_or(0);
  rest = after_separators(*rest, 1);
  if (!rest)
  {
    return std::nullopt;
  }
  out.ip = scan_dotted(*rest);
  rest = after_separators(*rest, 1);
  if (rest)
  {
    out.gateway = scan_dotted(*rest);
  }
  return out;
}

// a.b.c.d of the four bytes, most significant first.
void format_ipv4(uint32_t ip, char (&out)[kIpv4TextCap])
{
  std::snprintf(out, sizeof out, "%u.%u.%u.%u", static_cast<unsigned>(ip >> 24),
                static_cast<unsigned>((ip >> 16) & 0xffu), static_cast<unsigned>((ip >> 8) & 0xffu),
                static_cast<unsigned>(ip & 0xffu));
}

// Builds <proof 32>:<device IV 16>:resp_discovery_clu:<sn 8 hex>:<mac 12 hex>; nullopt for wrong field
// lengths, overlapping buffers or a too short `out`.
std::optional<size_t> build_discovery_response(std::span<const uint8_t> proof, std::span<const uint8_t> device_iv,
                                               uint32_t sn, std::span<const uint8_t> mac, std::span<uint8_t> out)
{
  constexpr std::string_view kTail = "resp_discovery_clu:";
  if (proof.size() != kDiscoveryInner || device_iv.size() != kAesBlock || mac.size() != kMacLen)
  {
    return std::nullopt;
  }
  const size_t need = proof.size() + 1 + device_iv.size() + 1 + kTail.size() + 8 + 1 + kMacLen * 2;
  if (ranges_overlap(proof.data(), proof.size(), out.data(), out.size()) ||
      ranges_overlap(device_iv.data(), device_iv.size(), out.data(), out.size()) ||
      ranges_overlap(mac.data(), mac.size(), out.data(), out.size()))
  {
    return std::nullopt;
  }
  return write_exact(out, need, [&](uint8_t *dest, size_t cap, size_t &used)
  {
    char hex_sn[8];
    char hex_mac[kMacLen * 2];
    format_hex8(sn, hex_sn);
    format_mac(std::span<const uint8_t, kMacLen>(mac.data(), kMacLen), hex_mac);
    bool ok = append_bytes(dest, cap, used, proof.data(), proof.size());
    ok = ok && append_view(dest, cap, used, ":");
    ok = ok && append_bytes(dest, cap, used, device_iv.data(), device_iv.size());
    ok = ok && append_view(dest, cap, used, ":");
    ok = ok && append_view(dest, cap, used, kTail);
    ok = ok && append_bytes(dest, cap, used, hex_sn, sizeof(hex_sn));
    ok = ok && append_view(dest, cap, used, ":");
    ok = ok && append_bytes(dest, cap, used, hex_mac, sizeof(hex_mac));
    return ok;
  });
}

// Builds resp:<ip>:<session 8 hex>:<result> of resp_frame_size() bytes; nullopt for an empty address,
// overlapping buffers or a too short `out`.
std::optional<size_t> build_resp(std::string_view ip, uint32_t session, std::string_view result, std::span<uint8_t> out)
{
  constexpr std::string_view kPrefix = "resp:";
  const size_t need = resp_frame_size(ip.size(), result.size());
  if (ip.empty() || ranges_overlap(ip.data(), ip.size(), out.data(), out.size()) ||
      ranges_overlap(result.data(), result.size(), out.data(), out.size()))
  {
    return std::nullopt;
  }
  return write_exact(out, need, [&](uint8_t *dest, size_t cap, size_t &used)
  {
    char hex_session[8];
    format_hex8(session, hex_session);
    bool ok = append_view(dest, cap, used, kPrefix);
    ok = ok && append_view(dest, cap, used, ip);
    ok = ok && append_view(dest, cap, used, ":");
    ok = ok && append_bytes(dest, cap, used, hex_session, sizeof(hex_session));
    ok = ok && append_view(dest, cap, used, ":");
    ok = ok && append_view(dest, cap, used, result);
    return ok;
  });
}

// Builds resp_set_clu_ip:<sn 8 hex>:<ip>.
std::optional<size_t> build_resp_set_clu_ip(uint32_t sn, std::string_view ip, std::span<uint8_t> out)
{
  constexpr std::string_view kPrefix = "resp_set_clu_ip:";
  const size_t need = resp_with_ip_size(kPrefix, ip, "") + 8 + 1;
  if (ip.empty() || ranges_overlap(ip.data(), ip.size(), out.data(), out.size()))
  {
    return std::nullopt;
  }
  return write_exact(out, need, [&](uint8_t *dest, size_t cap, size_t &used)
  {
    char hex_sn[8];
    format_hex8(sn, hex_sn);
    bool ok = append_view(dest, cap, used, kPrefix);
    ok = ok && append_bytes(dest, cap, used, hex_sn, sizeof(hex_sn));
    ok = ok && append_view(dest, cap, used, ":");
    ok = ok && append_view(dest, cap, used, ip);
    return ok;
  });
}

} // namespace grenton::proto
