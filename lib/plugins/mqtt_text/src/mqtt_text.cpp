// Texts of the MQTT plugin: validation of topics, client id and field path, and the
// default topics (mqtt_text.h).  Pure logic without dependencies (lib/plugins/mqtt_text), so lib/core/settings_model
// can validate the broker settings with it.

#include "mqtt_text.h"

#include <cstdio>
#include <cstring>

namespace mqtt_model
{
namespace
{

// True for a letter or a digit.
bool alnum(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

// True for a character of a client id or of one name of a field path: letter, digit, '-' or '_'.
bool name_char(char c)
{
  return alnum(c) || c == '-' || c == '_';
}

// First and last code point of the C1 controls.
constexpr uint32_t kC1First = 0x80;
constexpr uint32_t kC1Last = 0x9F;

// Check of one ASCII byte of a topic: control characters (C0, 0x7F) and wildcards are refused.
TopicError ascii_check(unsigned char c)
{
  if (c < 0x20 || c == 0x7F)
  {
    return TopicError::Control;
  }
  if (c == '+' || c == '#')
  {
    return TopicError::Wildcard;
  }
  return TopicError::Ok;
}

// Length of the sequence started by the non-ASCII byte `lead` and the allowed range of its second byte
// (RFC 3629 table: excludes overlong forms, surrogates and code points above U+10FFFF).  Returns 0 for a
// byte that cannot start a sequence.
std::size_t utf8_lead(unsigned char lead, unsigned char &lo, unsigned char &hi)
{
  lo = 0x80;
  hi = 0xBF;
  if (lead >= 0xC2 && lead <= 0xDF)
  {
    return 2;
  }
  if (lead >= 0xE0 && lead <= 0xEF)
  {
    lo = lead == 0xE0 ? 0xA0 : 0x80;
    hi = lead == 0xED ? 0x9F : 0xBF;
    return 3;
  }
  if (lead >= 0xF0 && lead <= 0xF4)
  {
    lo = lead == 0xF0 ? 0x90 : 0x80;
    hi = lead == 0xF4 ? 0x8F : 0xBF;
    return 4;
  }
  return 0;
}

// Decodes the multi-byte sequence at `p` into `cp`.  Returns its length, 0 when it is malformed
// (a NUL inside a sequence counts as truncation, since it fails the continuation range).
std::size_t utf8_sequence(const unsigned char *p, uint32_t &cp)
{
  unsigned char lo = 0;
  unsigned char hi = 0;
  const std::size_t n = utf8_lead(p[0], lo, hi);
  if (n == 0 || p[1] < lo || p[1] > hi)
  {
    return 0;
  }
  // Payload bits of the lead byte: 5, 4 or 3 for a 2-, 3- or 4-byte sequence.
  cp = p[0] & (0x7Fu >> n);
  for (std::size_t i = 1; i < n; ++i)
  {
    if ((p[i] & 0xC0) != 0x80)
    {
      return 0;
    }
    cp = (cp << 6) | (p[i] & 0x3Fu);
  }
  return n;
}

// Writes the snprintf result into `out`; on truncation or error empties `out` and returns false.
bool fits(int written, char *out, std::size_t cap)
{
  if (written < 0 || static_cast<std::size_t>(written) >= cap)
  {
    out[0] = '\0';
    return false;
  }
  return true;
}

} // namespace

// Strict rule of the settings prefix: printable ASCII, no space or wildcard, no empty level after the first one.
bool prefix_valid(const char *prefix, std::size_t max_len)
{
  if (prefix == nullptr || prefix[0] == '\0' || std::strlen(prefix) > max_len)
  {
    return false;
  }
  // Any character but '/' as the "previous" one lets a single leading '/' through; "//" still meets a '/' before.
  char prev = '\0';
  for (const char *p = prefix; *p != '\0'; ++p)
  {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c <= 0x20 || c > 0x7e || c == '+' || c == '#')
    {
      return false;
    }
    // A '/' after another '/' makes an empty level.
    if (c == '/' && prev == '/')
    {
      return false;
    }
    prev = static_cast<char>(c);
  }
  return prev != '/';
}

namespace
{

// Checks every character of the NUL-terminated `p`: ASCII directly (wildcards refused unless
// `wildcards_ok`), multi-byte sequences through utf8_sequence().  Returns the first problem or Ok.
TopicError chars_check(const unsigned char *p, bool wildcards_ok)
{
  while (*p != 0)
  {
    if (*p < 0x80)
    {
      const TopicError e = ascii_check(*p);
      if (e != TopicError::Ok && !(wildcards_ok && e == TopicError::Wildcard))
      {
        return e;
      }
      ++p;
      continue;
    }
    uint32_t cp = 0;
    const std::size_t n = utf8_sequence(p, cp);
    if (n == 0)
    {
      return TopicError::BadUtf8;
    }
    // C1 controls are well-formed UTF-8, but MQTT 3.1.1 1.5.3 lets the receiver refuse them.
    if (cp >= kC1First && cp <= kC1Last)
    {
      return TopicError::Control;
    }
    p += n;
  }
  return TopicError::Ok;
}

} // namespace

// Length first, then each character (chars_check, wildcards refused).
TopicError topic_check(const char *topic, std::size_t max_len)
{
  if (topic == nullptr || topic[0] == '\0')
  {
    return TopicError::Empty;
  }
  if (std::strlen(topic) > max_len)
  {
    return TopicError::TooLong;
  }
  return chars_check(reinterpret_cast<const unsigned char *>(topic), false);
}

// Length in bytes, then the characters of a topic with the wildcards allowed.
bool display_name_valid(const char *name, std::size_t max_len)
{
  return name != nullptr && std::strlen(name) <= max_len &&
         chars_check(reinterpret_cast<const unsigned char *>(name), true) == TopicError::Ok;
}

// One trailing '/' goes when something other than '/' stands before it.
bool prefix_normalize(char *prefix)
{
  if (prefix == nullptr)
  {
    return false;
  }
  const std::size_t n = std::strlen(prefix);
  if (n < 2 || prefix[n - 1] != '/' || prefix[n - 2] == '/')
  {
    return false;
  }
  prefix[n - 1] = '\0';
  return true;
}

// Wrapper over topic_check().
bool topic_valid(const char *topic, std::size_t max_len)
{
  return topic_check(topic, max_len) == TopicError::Ok;
}

// Fixed Polish text per reason; the length limit is formatted in.
const char *topic_error_text(TopicError error, std::size_t max_len, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return "";
  }
  switch (error)
  {
  case TopicError::Ok: std::snprintf(out, cap, "ok"); break;
  case TopicError::Empty: std::snprintf(out, cap, "temat jest pusty"); break;
  case TopicError::TooLong:
    std::snprintf(out, cap, "temat za długi (max %lu znaków)", static_cast<unsigned long>(max_len));
    break;
  case TopicError::Wildcard: std::snprintf(out, cap, "temat nie może zawierać „+” ani „#”"); break;
  case TopicError::Control: std::snprintf(out, cap, "temat zawiera znak sterujący"); break;
  case TopicError::BadUtf8: std::snprintf(out, cap, "temat nie jest poprawnym UTF-8"); break;
  }
  return out;
}

// Empty or names characters only.
bool client_id_valid(const char *id, std::size_t max_len)
{
  if (id == nullptr)
  {
    return false;
  }
  const std::size_t len = std::strlen(id);
  if (len > max_len)
  {
    return false;
  }
  for (std::size_t i = 0; i < len; ++i)
  {
    if (!name_char(id[i]))
    {
      return false;
    }
  }
  return true;
}

// Empty, or names separated by single dots, no dot at either end.
bool field_path_valid(const char *path, std::size_t max_len)
{
  if (path == nullptr)
  {
    return false;
  }
  const std::size_t len = std::strlen(path);
  if (len == 0)
  {
    return true;
  }
  if (len > max_len)
  {
    return false;
  }
  char prev = '.';
  for (std::size_t i = 0; i < len; ++i)
  {
    const char c = path[i];
    if (c == '.')
    {
      if (prev == '.')
      {
        return false;
      }
    }
    else if (!name_char(c))
    {
      return false;
    }
    prev = c;
  }
  return prev != '.';
}

// The configured prefix wins; an empty one becomes "/cluBridge/<host>" (op. 2026-11-05).
bool effective_prefix(char *out, std::size_t cap, const char *prefix, const char *host)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  const bool own = prefix != nullptr && prefix[0] != '\0';
  const int n = own ? std::snprintf(out, cap, "%s", prefix)
                    : std::snprintf(out, cap, "/cluBridge/%s", host != nullptr ? host : "");
  if (!fits(n, out, cap) || !prefix_valid(out, cap - 1))
  {
    out[0] = '\0';
    return false;
  }
  return true;
}

// "<prefix>/<sn>/<port>/state" or ".../set".
bool port_topic(char *out, std::size_t cap, const char *prefix, uint32_t sn, const char *port, bool output)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  const int n = std::snprintf(out, cap, "%s/%lu/%s/%s", prefix, static_cast<unsigned long>(sn), port,
                              output ? "state" : "set");
  return fits(n, out, cap);
}

// "<prefix>/status".
bool status_topic(char *out, std::size_t cap, const char *prefix)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  return fits(std::snprintf(out, cap, "%s/status", prefix), out, cap);
}

// Text check, then the BEGIN line at the start and an END line after it.
bool ca_pem_valid(const char *data, std::size_t len)
{
  static constexpr char kBegin[] = "-----BEGIN CERTIFICATE-----";
  static constexpr char kEnd[] = "-----END CERTIFICATE-----";
  if (data == nullptr || len < sizeof kBegin - 1 + sizeof kEnd - 1)
  {
    return false;
  }
  for (std::size_t i = 0; i < len; ++i)
  {
    const unsigned char c = static_cast<unsigned char>(data[i]);
    if ((c < 0x20 || c > 0x7e) && c != '\r' && c != '\n' && c != '\t')
    {
      return false;
    }
  }
  if (std::strncmp(data, kBegin, sizeof kBegin - 1) != 0)
  {
    return false;
  }
  const std::size_t n = sizeof kEnd - 1;
  for (std::size_t i = sizeof kBegin - 1; i + n <= len; ++i)
  {
    if (std::strncmp(data + i, kEnd, n) == 0)
    {
      return true;
    }
  }
  return false;
}

// ASCII is one byte; a lead byte gives the length and the range of the second byte (utf8_lead), the rest must be
// continuation bytes, all within `left`.
std::size_t utf8_char_len(const unsigned char *p, std::size_t left)
{
  if (p[0] < 0x80)
  {
    return 1;
  }
  unsigned char lo = 0;
  unsigned char hi = 0;
  const std::size_t n = utf8_lead(p[0], lo, hi);
  if (n == 0 || left < n || p[1] < lo || p[1] > hi)
  {
    return 0;
  }
  for (std::size_t i = 2; i < n; ++i)
  {
    if ((p[i] & 0xC0) != 0x80)
    {
      return 0;
    }
  }
  return n;
}

} // namespace mqtt_model
