// `ipconfig` state of the port 24 shell from the panel network snapshot (see shell_net.h).  Pure logic, tested
// natively (test_telnet_shell).

#include "shell_net.h"

#include <cstring>

namespace telnetshell
{
namespace
{

// Value of a hex digit, -1 for anything else.
int hex_value(char c)
{
  if (c >= '0' && c <= '9')
  {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f')
  {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F')
  {
    return c - 'A' + 10;
  }
  return -1;
}

// Parsed address or 0 when the text is missing or invalid.
std::uint32_t address_or_zero(const char *text)
{
  std::uint32_t v = 0;
  return parse_ipv4(text, v) ? v : 0;
}

} // namespace

// Four decimal octets 0..255 with three dots and nothing else.
bool parse_ipv4(const char *text, std::uint32_t &out)
{
  out = 0;
  if (text == nullptr)
  {
    return false;
  }
  std::uint32_t value = 0;
  const char *p = text;
  for (int octet = 0; octet < 4; ++octet)
  {
    if (*p < '0' || *p > '9')
    {
      return false;
    }
    std::uint32_t part = 0;
    int digits = 0;
    while (*p >= '0' && *p <= '9' && digits < 4)
    {
      part = part * 10 + static_cast<std::uint32_t>(*p - '0');
      ++p;
      ++digits;
    }
    if (part > 255 || digits > 3)
    {
      return false;
    }
    value = (value << 8) | part;
    if (octet < 3)
    {
      if (*p != '.')
      {
        return false;
      }
      ++p;
    }
  }
  if (*p != '\0')
  {
    return false;
  }
  out = value;
  return true;
}

// "aa:bb:cc:dd:ee:ff" (or with '-'): exactly 17 characters.
bool parse_mac(const char *text, std::uint8_t (&out)[6])
{
  std::memset(out, 0, sizeof out);
  if (text == nullptr || std::strlen(text) != 17)
  {
    return false;
  }
  std::uint8_t tmp[6] = {};
  for (int i = 0; i < 6; ++i)
  {
    const int hi = hex_value(text[i * 3]);
    const int lo = hex_value(text[i * 3 + 1]);
    const char sep = text[i * 3 + 2];
    if (hi < 0 || lo < 0 || (i < 5 && sep != ':' && sep != '-'))
    {
      return false;
    }
    tmp[i] = static_cast<std::uint8_t>(hi * 16 + lo);
  }
  std::memcpy(out, tmp, sizeof out);
  return true;
}

// The loop of Shell_parse_ip_address: digits add to the current part, a dot starts the next one, another character
// fails; the loop stops at the end, after 16 characters or after the fourth dot.  The address is built only when the
// text ended with exactly three dots; a part above 255 then fails.
bool clu_parse_ip(const char *text, std::uint32_t &out)
{
  constexpr std::size_t kMaxChars = 16;
  constexpr std::uint32_t kParts = 4;
  std::uint32_t num[kParts] = {};
  std::uint32_t index = 0;
  std::size_t i = 0;
  if (text == nullptr)
  {
    return false;
  }
  for (; text[i] != '\0' && i < kMaxChars && index < kParts; ++i)
  {
    if (text[i] >= '0' && text[i] <= '9')
    {
      num[index] = num[index] * 10u + static_cast<std::uint32_t>(text[i] - '0');
    }
    else if (text[i] == '.')
    {
      index += 1;
    }
    else
    {
      return false;
    }
  }
  std::uint32_t value = 0;
  if (text[i] == '\0' && index == kParts - 1)
  {
    for (std::uint32_t part = 0; part < kParts; ++part)
    {
      if (num[part] > 255u)
      {
        return false;
      }
      value = (value << 8) | num[part];
    }
  }
  out = value;
  return true;
}

// The pairs of Shell_parse_enet_address at 0, 3, .. 15: two hex digits and ':' or the end.
bool clu_parse_mac(const char *text, std::uint8_t (&out)[6])
{
  constexpr std::size_t kMacText = 17;
  if (text == nullptr || std::strlen(text) != kMacText)
  {
    return false;
  }
  std::uint8_t tmp[6] = {};
  for (std::size_t i = 0, j = 0; i < kMacText - 1; i += 3, ++j)
  {
    const int hi = hex_value(text[i]);
    const int lo = hex_value(text[i + 1]);
    const char sep = text[i + 2];
    if (hi < 0 || lo < 0 || (sep != ':' && sep != '\0'))
    {
      return false;
    }
    tmp[j] = static_cast<std::uint8_t>(hi * 16 + lo);
  }
  std::memcpy(out, tmp, sizeof out);
  return true;
}

// Decision of the mapping in the header.
NetInfo make_net_info(const NetInput &in)
{
  NetInfo info;
  if (in.wifi_off)
  {
    info.bind = BindState::Init;
    return info;
  }
  parse_mac(in.mac, info.mac);
  if (in.override_kind == NetOverride::Unbound)
  {
    // ipcfg_unbind_internal_actual: no address, the link is not touched.
    info.bind = BindState::Unbound;
    info.link = in.uplink_up;
    return info;
  }
  if (!in.uplink_up)
  {
    info.bind = BindState::Unbound;
    return info;
  }
  info.link = true;
  switch (in.override_kind)
  {
  case NetOverride::StaticIp:
    info.bind = BindState::StaticIp;
    break;
  case NetOverride::DhcpNoAuto:
    info.bind = BindState::DhcpNoAuto;
    break;
  case NetOverride::Dhcp:
    info.bind = BindState::Dhcp;
    break;
  case NetOverride::None:
  case NetOverride::Unbound:
  {
    const char *mode = in.ip_mode != nullptr ? in.ip_mode : "";
    const bool dhcp = std::strcmp(mode, "dhcp") == 0 || (std::strcmp(mode, "clu") == 0 && !in.om_ip_set);
    info.bind = dhcp ? BindState::Dhcp : BindState::StaticIp;
    break;
  }
  }
  info.ip = address_or_zero(in.ip);
  info.mask = address_or_zero(in.mask);
  info.gateway = address_or_zero(in.gateway);
  info.dns = address_or_zero(in.dns);
  return info;
}

} // namespace telnetshell
