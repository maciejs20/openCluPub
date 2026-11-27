// Send budget, message copy, JSON field paths and the listen session of the MQTT plugin (mqtt_inspect.h).  Pure
// logic, part of lib/plugins/mqtt_model.

#include "mqtt_inspect.h"
#include "mqtt_text.h"

#include <cstdio>
#include <cstring>
#include <string_view>

#include "utf8.h"

namespace mqtt_model
{
namespace
{

// Opening and the two endings of field_missing_text (Polish texts of the page).
constexpr char kMissingHead[] = "W ostatniej wiadomości nie ma pola „";
constexpr char kMissingMid[] = "” – ";
constexpr char kMissingList[] = "dostępne: ";
constexpr char kMissingNone[] = "wiadomość nie ma pól z wartością";
constexpr char kSep[] = ", ";
constexpr char kEllipsis[] = "…";

// Appends `text` at `pos` of `out` (`cap` bytes with the NUL).  Returns false (nothing written) when it does not
// fit with the NUL.
bool append(char *out, std::size_t cap, std::size_t &pos, const char *text)
{
  const std::size_t n = std::strlen(text);
  if (pos + n + 1 > cap)
  {
    return false;
  }
  std::memcpy(out + pos, text, n);
  pos += n;
  out[pos] = '\0';
  return true;
}

// True when a name can be one level of a field path: not empty and without '.'.
bool path_name_ok(const char *name)
{
  return name != nullptr && name[0] != '\0' && std::strchr(name, '.') == nullptr;
}

// Adds `path` (`len` characters) to `out` unless the list is full (then more = true).
void add_path(KeyPaths &out, const char *path, std::size_t len)
{
  if (out.count >= kKeyPathsMax)
  {
    out.more = true;
    return;
  }
  std::memcpy(out.path[out.count], path, len);
  out.path[out.count][len] = '\0';
  ++out.count;
}

// Walks object `obj` whose path so far is the first `len` characters of `prefix` (buffer of kFieldCap + 1):
// values are added, objects entered, arrays skipped.  A path over `field_max` (or over the buffer) is left out
// with more = true; the recursion depth is bounded by the path length (each level adds at least two characters).
void walk_object(JsonObjectConst obj, char *prefix, std::size_t len, std::size_t field_max, KeyPaths &out)
{
  for (JsonPairConst kv : obj)
  {
    const char *name = kv.key().c_str();
    const JsonVariantConst v = kv.value();
    if (!path_name_ok(name) || v.is<JsonArrayConst>())
    {
      continue;
    }
    const std::size_t name_len = std::strlen(name);
    const std::size_t sep = len > 0 ? 1 : 0;
    const std::size_t total = len + sep + name_len;
    if (total > field_max || total > kFieldCap)
    {
      out.more = true;
      continue;
    }
    if (sep != 0)
    {
      prefix[len] = '.';
    }
    std::memcpy(prefix + len + sep, name, name_len);
    prefix[total] = '\0';
    if (v.is<JsonObjectConst>())
    {
      walk_object(v.as<JsonObjectConst>(), prefix, total, field_max, out);
    }
    else
    {
      add_path(out, prefix, total);
    }
    prefix[len] = '\0';
  }
}

// Allocator handed to ArduinoJson when the caller gives none.
ArduinoJson::Allocator *pick(ArduinoJson::Allocator *alloc)
{
  return alloc != nullptr ? alloc : ArduinoJson::detail::DefaultAllocator::instance();
}

// Next level of `p` (the text up to '/' or the end) and its length; `p` moves past the level and its '/'.  Returns
// false at the end (no level left).  `last` is true when no '/' followed.
bool next_level(const char *&p, const char *&level, std::size_t &n, bool &last)
{
  if (p == nullptr)
  {
    return false;
  }
  level = p;
  const char *slash = std::strchr(p, '/');
  n = slash != nullptr ? static_cast<std::size_t>(slash - p) : std::strlen(p);
  last = slash == nullptr;
  p = slash != nullptr ? slash + 1 : nullptr;
  return true;
}

// Appends the names of `paths` to `out` at `pos` (`cap` bytes with the NUL), separated by ", ", while each fits
// with room for ", …"; a list cut there, or with more names than listed, ends with ", …" ("…" alone when not even
// the first name fits).  The caller made sure the ellipsis itself fits.
void append_paths(const KeyPaths &paths, char *out, std::size_t cap, std::size_t &pos)
{
  // Room for the ellipsis is kept until the last name is written.
  const std::size_t reserve = std::strlen(kSep) + std::strlen(kEllipsis);
  for (uint8_t i = 0; i < paths.count; ++i)
  {
    const bool last = i + 1 == paths.count && !paths.more;
    const std::size_t sep = i > 0 ? std::strlen(kSep) : 0;
    const std::size_t need = sep + std::strlen(paths.path[i]) + (last ? 0 : reserve);
    if (pos + need + 1 > cap)
    {
      append(out, cap, pos, i > 0 ? kSep : "");
      append(out, cap, pos, kEllipsis);
      return;
    }
    if (i > 0)
    {
      append(out, cap, pos, kSep);
    }
    append(out, cap, pos, paths.path[i]);
  }
  if (paths.more)
  {
    append(out, cap, pos, paths.count > 0 ? kSep : "");
    append(out, cap, pos, kEllipsis);
  }
}

} // namespace

// --- Send budget ---

// A fresh budget.
SendBudget send_budget(uint32_t now_ms, uint16_t messages, uint32_t max_ms)
{
  SendBudget b;
  b.left = messages;
  b.start_ms = now_ms;
  b.max_ms = max_ms;
  return b;
}

// Wrap-safe elapsed time.
bool send_allowed(const SendBudget &b, uint32_t now_ms)
{
  return b.left > 0 && now_ms - b.start_ms < b.max_ms;
}

// Never below zero.
void send_used(SendBudget &b)
{
  if (b.left > 0)
  {
    --b.left;
  }
}

// --- Message copy ---

// Character by character, so a cut never splits one.
MessageCopy copy_message(const char *data, std::size_t len, char *out, std::size_t cap)
{
  MessageCopy r;
  if (out == nullptr || cap == 0)
  {
    return r;
  }
  const auto *p = reinterpret_cast<const unsigned char *>(data);
  std::size_t in = 0;
  std::size_t pos = 0;
  while (in < len && data != nullptr)
  {
    std::size_t n = p[in] == 0 ? 0 : core_text::utf8_char_len(std::string_view(data + in, len - in), 0);
    const std::size_t out_n = n == 0 ? 1 : n;
    if (pos + out_n + 1 > cap)
    {
      r.truncated = true;
      break;
    }
    if (n == 0)
    {
      out[pos] = '?';
      n = 1;
    }
    else
    {
      std::memcpy(out + pos, data + in, n);
    }
    pos += out_n;
    in += n;
  }
  out[pos] = '\0';
  r.len = static_cast<uint16_t>(pos);
  return r;
}

// --- JSON field paths ---

// Parse, then walk the root object.
bool json_key_paths(const char *data, std::size_t len, std::size_t field_max, ArduinoJson::Allocator *alloc,
                    KeyPaths &out)
{
  out = KeyPaths{};
  if (data == nullptr || len == 0)
  {
    return false;
  }
  JsonDocument doc(pick(alloc));
  if (deserializeJson(doc, data, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>())
  {
    return false;
  }
  char prefix[kFieldCap + 1] = {};
  walk_object(doc.as<JsonObjectConst>(), prefix, 0, field_max, out);
  return true;
}

// The head, then the list name by name while it fits with room for the ending.
std::size_t field_missing_text(const char *field, const KeyPaths &paths, char *out, std::size_t cap)
{
  std::size_t pos = 0;
  if (out == nullptr || cap == 0)
  {
    return 0;
  }
  out[0] = '\0';
  const char *tail = paths.count == 0 && !paths.more ? kMissingNone : kMissingList;
  if (!append(out, cap, pos, kMissingHead) || !append(out, cap, pos, field != nullptr ? field : "") ||
      !append(out, cap, pos, kMissingMid) || !append(out, cap, pos, tail))
  {
    out[0] = '\0';
    return 0;
  }
  if (tail == kMissingNone)
  {
    return pos;
  }
  if (pos + std::strlen(kSep) + std::strlen(kEllipsis) + 1 > cap)
  {
    out[0] = '\0';
    return 0;
  }
  append_paths(paths, out, cap, pos);
  return pos;
}

// --- Topic filter ---

// Level by level.
FilterError listen_filter_check(const char *filter, std::size_t max_len)
{
  if (filter == nullptr || filter[0] == '\0')
  {
    return FilterError::Empty;
  }
  if (std::strlen(filter) > max_len)
  {
    return FilterError::TooLong;
  }
  const char *p = filter;
  const char *level = nullptr;
  std::size_t n = 0;
  bool last = false;
  bool first = true;
  while (next_level(p, level, n, last))
  {
    const bool plus = std::memchr(level, '+', n) != nullptr;
    const bool hash = std::memchr(level, '#', n) != nullptr;
    if ((plus || hash) && n != 1)
    {
      return FilterError::BadWildcard;
    }
    if (hash && !last)
    {
      return FilterError::BadWildcard;
    }
    if (first && (n == 0 || plus || hash))
    {
      return FilterError::NoRoot;
    }
    first = false;
  }
  return FilterError::Ok;
}

// Fixed API text per error.
const char *filter_error_name(FilterError e)
{
  switch (e)
  {
  case FilterError::Ok: return "ok";
  case FilterError::Empty: return "empty";
  case FilterError::TooLong: return "too_long";
  case FilterError::BadWildcard: return "bad_wildcard";
  case FilterError::NoRoot: return "no_root";
  }
  return "?";
}

// Level by level; '#' takes the rest (and the parent level itself).
bool topic_matches(const char *filter, const char *topic)
{
  if (filter == nullptr || topic == nullptr)
  {
    return false;
  }
  const char *f = filter;
  const char *t = topic;
  const char *fl = nullptr;
  const char *tl = nullptr;
  std::size_t fn = 0;
  std::size_t tn = 0;
  bool flast = false;
  bool tlast = false;
  while (next_level(f, fl, fn, flast))
  {
    if (fn == 1 && fl[0] == '#')
    {
      return true;
    }
    // The topic ended before a level that is not '#' ("a/#" matching "a" returned above).
    if (!next_level(t, tl, tn, tlast))
    {
      return false;
    }
    if (!(fn == 1 && fl[0] == '+') && (fn != tn || std::strncmp(fl, tl, fn) != 0))
    {
      return false;
    }
  }
  return t == nullptr;
}

// --- Listen store ---

// Every entry gets its slice of the pool.
void listen_store_init(ListenStore &s, ListenEntry *entries, uint8_t cap, char *pool, uint16_t payload_cap)
{
  s = ListenStore{};
  s.entries = entries;
  s.cap = entries != nullptr && pool != nullptr ? cap : 0;
  s.payload_cap = payload_cap;
  for (uint8_t i = 0; i < s.cap; ++i)
  {
    entries[i] = ListenEntry{};
    entries[i].payload = pool + static_cast<std::size_t>(i) * (payload_cap + 1u);
    entries[i].payload[0] = '\0';
  }
}

// Known topic first, then a free entry.
ListenPut listen_put(ListenStore &s, const char *topic, const char *data, std::size_t len, uint32_t now_ms)
{
  ListenEntry *e = nullptr;
  ListenPut result = ListenPut::Updated;
  for (uint8_t i = 0; i < s.count; ++i)
  {
    if (std::strcmp(s.entries[i].topic, topic) == 0)
    {
      e = &s.entries[i];
      break;
    }
  }
  if (e == nullptr)
  {
    if (std::strlen(topic) > kTopicCap)
    {
      ++s.dropped;
      return ListenPut::TooLong;
    }
    if (s.count >= s.cap)
    {
      ++s.dropped;
      return ListenPut::Full;
    }
    e = &s.entries[s.count++];
    std::snprintf(e->topic, sizeof e->topic, "%s", topic);
    e->count = 0;
    result = ListenPut::Added;
  }
  const MessageCopy c = copy_message(data, len, e->payload, s.payload_cap + 1u);
  e->len = c.len;
  e->truncated = c.truncated;
  e->at_ms = now_ms;
  ++e->count;
  return result;
}

// --- Listen decisions ---

// Both ends included.
bool listen_duration_ok(uint32_t duration_s, uint32_t min_s, uint32_t max_s)
{
  return duration_s >= min_s && duration_s <= max_s;
}

// Exact text comparison: the broker treats an equal filter as the same subscription.
bool listen_needs_subscription(const char *filter, const char *const *subscribed, std::size_t n)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (subscribed[i] != nullptr && subscribed[i][0] != '\0' && std::strcmp(subscribed[i], filter) == 0)
    {
      return false;
    }
  }
  return true;
}

// Shared with another channel or with the listen session = no broker call.
bool unsubscribe_needed(const char *topic, const char *const *subscribed, std::size_t n, std::size_t self,
                        const char *listen_filter)
{
  if (topic == nullptr || topic[0] == '\0')
  {
    return false;
  }
  for (std::size_t k = 0; k < n; ++k)
  {
    if (k != self && subscribed[k] != nullptr && std::strcmp(subscribed[k], topic) == 0)
    {
      return false;
    }
  }
  return listen_filter == nullptr || std::strcmp(listen_filter, topic) != 0;
}

// Wrap-safe; a started second counts as a whole one.
uint32_t listen_remaining_s(uint32_t start_ms, uint32_t duration_ms, uint32_t now_ms)
{
  const uint32_t elapsed = now_ms - start_ms;
  if (elapsed >= duration_ms)
  {
    return 0;
  }
  return (duration_ms - elapsed + 999u) / 1000u;
}

// Strictly below the per-pass budget.
bool subscribe_call_allowed(uint8_t sent, uint8_t per_step)
{
  return sent < per_step;
}

} // namespace mqtt_model
