// Press gestures of an MQTT binary input (mqtt_gesture.h).  Pure logic, part of lib/plugins/mqtt_model.

#include "mqtt_gesture.h"

#include <cstdio>
#include <cstring>

namespace mqtt_model
{
namespace
{

// Prefix of the hold gesture; the seconds follow.
constexpr char kHoldPrefix[] = "hold:";
constexpr std::size_t kHoldPrefixLen = sizeof kHoldPrefix - 1;
// Most digits of the hold seconds (a 16-bit limit has at most 5).
constexpr std::size_t kHoldDigitsMax = 5;

// True when `len` bytes of `text` are exactly the NUL-terminated `word`.
bool equals(const char *text, std::size_t len, const char *word)
{
  return std::strlen(word) == len && std::strncmp(text, word, len) == 0;
}

// Seconds of "hold:<s>": digits only, no leading zero, 1..max.  Returns false for anything else.
bool hold_seconds(const char *digits, std::size_t n, uint16_t max_s, uint16_t &out)
{
  if (n == 0 || n > kHoldDigitsMax || digits[0] == '0')
  {
    return false;
  }
  uint32_t v = 0;
  for (std::size_t i = 0; i < n; ++i)
  {
    if (digits[i] < '0' || digits[i] > '9')
    {
      return false;
    }
    v = v * 10u + static_cast<uint32_t>(digits[i] - '0');
  }
  if (v > max_s)
  {
    return false;
  }
  out = static_cast<uint16_t>(v);
  return true;
}

// True when time `at_ms` is reached at `now_ms` (wrapping clock).
bool reached(uint32_t now_ms, uint32_t at_ms)
{
  return static_cast<int32_t>(now_ms - at_ms) >= 0;
}

} // namespace

// Fixed words first, then the hold form.
bool parse_gesture(const char *text, std::size_t len, uint16_t hold_max_s, GestureKind &kind, uint16_t &hold_s)
{
  if (text == nullptr)
  {
    return false;
  }
  static constexpr struct
  {
    const char *word;
    GestureKind kind;
  } kWords[] = {{"click", GestureKind::Click}, {"short", GestureKind::Short}, {"long", GestureKind::Long}};
  for (const auto &w : kWords)
  {
    if (equals(text, len, w.word))
    {
      kind = w.kind;
      hold_s = 0;
      return true;
    }
  }
  uint16_t s = 0;
  if (len <= kHoldPrefixLen || std::strncmp(text, kHoldPrefix, kHoldPrefixLen) != 0 ||
      !hold_seconds(text + kHoldPrefixLen, len - kHoldPrefixLen, hold_max_s, s))
  {
    return false;
  }
  kind = GestureKind::Hold;
  hold_s = s;
  return true;
}

// One time per kind.
uint32_t gesture_press_ms(GestureKind kind, uint16_t hold_s, const GestureTimes &times)
{
  switch (kind)
  {
  case GestureKind::Click: return times.click_ms;
  case GestureKind::Short: return times.short_ms;
  case GestureKind::Long: return times.long_ms;
  case GestureKind::Hold: return static_cast<uint32_t>(hold_s) * 1000u;
  case GestureKind::None: break;
  }
  return 0;
}

// The payload words of parse_gesture().
void format_gesture(GestureKind kind, uint16_t hold_s, char *out, std::size_t size)
{
  if (out == nullptr || size == 0)
  {
    return;
  }
  switch (kind)
  {
  case GestureKind::Click: std::snprintf(out, size, "click"); return;
  case GestureKind::Short: std::snprintf(out, size, "short"); return;
  case GestureKind::Long: std::snprintf(out, size, "long"); return;
  case GestureKind::Hold: std::snprintf(out, size, "hold:%u", static_cast<unsigned>(hold_s)); return;
  case GestureKind::None: break;
  }
  out[0] = '\0';
}

// Idle starts at once; otherwise the queue takes it while it has room.
GestureOffer gesture_offer(GestureRun &r, uint32_t press_ms, uint8_t depth)
{
  if (r.phase == GesturePhase::Idle)
  {
    r.phase = GesturePhase::PressDue;
    r.press_ms = press_ms;
    return GestureOffer::Started;
  }
  const std::size_t limit = depth < kGestureQueueCap ? depth : kGestureQueueCap;
  if (r.queued >= limit)
  {
    return GestureOffer::Overflow;
  }
  r.queue[r.queued++] = press_ms;
  return GestureOffer::Queued;
}

// Edge by phase; a Pressed run releases once its time is reached.
GestureEdge gesture_edge(const GestureRun &r, uint32_t now_ms)
{
  switch (r.phase)
  {
  case GesturePhase::PressDue: return GestureEdge::Press;
  case GesturePhase::ReleaseDue: return GestureEdge::Release;
  case GesturePhase::Pressed: return reached(now_ms, r.release_at_ms) ? GestureEdge::Release : GestureEdge::None;
  case GesturePhase::Idle: break;
  }
  return GestureEdge::None;
}

// Advances by the posted edge; the press time counts from the posted press.
void gesture_posted(GestureRun &r, uint32_t now_ms)
{
  const GestureEdge e = gesture_edge(r, now_ms);
  if (e == GestureEdge::Press)
  {
    r.phase = GesturePhase::Pressed;
    r.release_at_ms = now_ms + r.press_ms;
    return;
  }
  if (e != GestureEdge::Release)
  {
    return;
  }
  if (r.queued == 0)
  {
    r = GestureRun{};
    return;
  }
  r.phase = GesturePhase::PressDue;
  r.press_ms = r.queue[0];
  for (uint8_t i = 1; i < r.queued; ++i)
  {
    r.queue[i - 1] = r.queue[i];
  }
  --r.queued;
}

// Everything goes; the level message sets the port.
void gesture_cancel(GestureRun &r)
{
  r = GestureRun{};
}

// A posted press needs its release; anything else is dropped.
void gesture_abort(GestureRun &r)
{
  const bool held = r.phase == GesturePhase::Pressed || r.phase == GesturePhase::ReleaseDue;
  r = GestureRun{};
  if (held)
  {
    r.phase = GesturePhase::ReleaseDue;
  }
}

// Any phase but Idle.
bool gesture_active(const GestureRun &r)
{
  return r.phase != GesturePhase::Idle;
}

// Appends unless owed already or full.
bool release_add(ReleaseList &l, uint32_t sn, uint8_t port)
{
  if (release_owed(l, sn, port))
  {
    return true;
  }
  if (l.count >= kReleaseCap)
  {
    return false;
  }
  l.sn[l.count] = sn;
  l.port[l.count] = port;
  ++l.count;
  return true;
}

// Linear search over at most kReleaseCap entries.
bool release_owed(const ReleaseList &l, uint32_t sn, uint8_t port)
{
  for (uint8_t i = 0; i < l.count; ++i)
  {
    if (l.sn[i] == sn && l.port[i] == port)
    {
      return true;
    }
  }
  return false;
}

// A held gesture always; a plain level 1 only when its channel goes.
bool owes_release(bool gesture_held, bool level_high, bool kept)
{
  return gesture_held || (level_high && !kept);
}

// Empty list.
void release_clear(ReleaseList &l)
{
  l = ReleaseList{};
}

// Compacts the kept entries to the front.
uint8_t release_prune(ReleaseList &l, ReleaseKeep keep)
{
  if (keep == nullptr)
  {
    return 0;
  }
  uint8_t kept = 0;
  const uint8_t before = l.count;
  for (uint8_t i = 0; i < l.count; ++i)
  {
    if (keep(l.sn[i]))
    {
      l.sn[kept] = l.sn[i];
      l.port[kept] = l.port[i];
      ++kept;
    }
  }
  l.count = kept;
  return static_cast<uint8_t>(before - kept);
}

// Compacts the refused entries to the front, keeping their order.
uint8_t release_flush(ReleaseList &l, ReleasePost post)
{
  uint8_t kept = 0;
  uint8_t posted = 0;
  for (uint8_t i = 0; i < l.count; ++i)
  {
    if (post != nullptr && post(l.sn[i], l.port[i]))
    {
      ++posted;
      continue;
    }
    l.sn[kept] = l.sn[i];
    l.port[kept] = l.port[i];
    ++kept;
  }
  l.count = kept;
  return posted;
}

} // namespace mqtt_model
