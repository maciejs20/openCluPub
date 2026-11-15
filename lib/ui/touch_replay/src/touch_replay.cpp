// Touch gesture trace of the web screen preview: validation of the request body, the finger position at
// a time and the replay merged with the real touch (lib/ui/touch_replay, see touch_replay.h).

#include "touch_replay.h"

namespace touch_replay
{

namespace
{

// Fewest points of a gesture: the press and the release.
constexpr uint16_t kMinPoints = 2;

// Reads one whole non-negative field `key` of `obj` into `out`.  false = missing, not a whole number,
// negative or above UINT32_MAX.
bool read_field(JsonObjectConst obj, const char *key, uint32_t &out)
{
  const JsonVariantConst v = obj[key];
  if (!v.is<uint32_t>())
  {
    return false;
  }
  out = v.as<uint32_t>();
  return true;
}

// Checks point `v` (index `index` of the trace, `prev` = the point before it) against `limits` and
// stores it in `out`.  Ok or the reason of the refusal.
TraceError parse_point(JsonVariantConst v, uint16_t index, const Point &prev, const Limits &limits, Point &out)
{
  const JsonObjectConst obj = v.as<JsonObjectConst>();
  uint32_t x = 0;
  uint32_t y = 0;
  uint32_t t = 0;
  if (obj.isNull() || !read_field(obj, "x", x) || !read_field(obj, "y", y) || !read_field(obj, "t", t))
  {
    return TraceError::BadPoint;
  }
  if (x >= limits.width || y >= limits.height)
  {
    return TraceError::OffScreen;
  }
  if (index == 0 && t != 0)
  {
    return TraceError::FirstNotZero;
  }
  // Checked before the duration so the time fits uint16_t when it is stored.
  if (t > limits.max_ms)
  {
    return TraceError::TooLong;
  }
  if (index > 0 && t < prev.t)
  {
    return TraceError::TimeBack;
  }
  out.x = static_cast<uint16_t>(x);
  out.y = static_cast<uint16_t>(y);
  out.t = static_cast<uint16_t>(t);
  return TraceError::Ok;
}

// Linear interpolation from `a` to `b` at `num / den` of the way (den > 0, num <= den).
uint16_t lerp(uint16_t a, uint16_t b, uint32_t num, uint32_t den)
{
  const int32_t delta = static_cast<int32_t>(b) - static_cast<int32_t>(a);
  // Rounded to the nearest pixel, half away from zero, so a symmetric swipe stays symmetric.
  const int32_t scaled = delta * static_cast<int32_t>(num);
  const int32_t half = static_cast<int32_t>(den / 2);
  const int32_t step = scaled >= 0 ? (scaled + half) / static_cast<int32_t>(den)
                                   : (scaled - half) / static_cast<int32_t>(den);
  return static_cast<uint16_t>(static_cast<int32_t>(a) + step);
}

} // namespace

// Validates and copies the trace (see touch_replay.h).
TraceError parse_trace(JsonVariantConst points, const Limits &limits, Point *out, uint16_t cap, uint16_t &count)
{
  count = 0;
  const JsonArrayConst arr = points.as<JsonArrayConst>();
  if (arr.isNull())
  {
    return TraceError::NotList;
  }
  const size_t size = arr.size();
  if (size < kMinPoints)
  {
    return TraceError::TooFew;
  }
  if (size > limits.max_points || size > cap)
  {
    return TraceError::TooMany;
  }
  uint16_t index = 0;
  Point prev;
  for (const JsonVariantConst v : arr)
  {
    const TraceError err = parse_point(v, index, prev, limits, out[index]);
    if (err != TraceError::Ok)
    {
      return err;
    }
    prev = out[index];
    ++index;
  }
  count = index;
  return TraceError::Ok;
}

// Polish API message of each refusal (shown by the web page as is).
const char *trace_error_text(TraceError error)
{
  switch (error)
  {
  case TraceError::Ok:
    return nullptr;
  case TraceError::NotList:
    return "brak listy punktów dotyku";
  case TraceError::TooFew:
    return "dotyk musi mieć co najmniej punkt naciśnięcia i puszczenia";
  case TraceError::TooMany:
    return "za dużo punktów dotyku";
  case TraceError::BadPoint:
    return "punkt dotyku musi mieć liczby całkowite x, y i t";
  case TraceError::OffScreen:
    return "punkt dotyku poza ekranem";
  case TraceError::FirstNotZero:
    return "pierwszy punkt dotyku musi mieć czas 0";
  case TraceError::TimeBack:
    return "czasy punktów dotyku nie mogą się cofać";
  case TraceError::TooLong:
    return "dotyk trwa za długo";
  }
  return "nieprawidłowy dotyk";
}

// Finger state at `elapsed_ms` (see touch_replay.h).
Sample sample_at(const Point *points, uint16_t count, uint32_t elapsed_ms)
{
  Sample s;
  if (points == nullptr || count == 0)
  {
    return s;
  }
  const Point &last = points[count - 1];
  if (elapsed_ms >= last.t)
  {
    s.x = last.x;
    s.y = last.y;
    return s;
  }
  s.pressed = true;
  // The first point has t = 0 <= elapsed < last.t, so a segment with a.t <= elapsed < b.t exists.
  for (uint16_t i = 0; i + 1 < count; ++i)
  {
    const Point &a = points[i];
    const Point &b = points[i + 1];
    if (elapsed_ms >= a.t && elapsed_ms < b.t)
    {
      const uint32_t num = elapsed_ms - a.t;
      const uint32_t den = static_cast<uint32_t>(b.t - a.t);
      s.x = lerp(a.x, b.x, num, den);
      s.y = lerp(a.y, b.y, num, den);
      return s;
    }
  }
  s.x = last.x;
  s.y = last.y;
  return s;
}

// Arms the replay (see touch_replay.h).
void Replay::start(const Point *points, uint16_t count)
{
  points_ = points;
  count_ = count;
  active_ = points != nullptr && count > 0;
  started_ = false;
  start_ms_ = 0;
}

// Next finger state; the first call is the press at the first point and starts the clock of the trace.
Sample Replay::next(uint32_t now_ms)
{
  if (!active_)
  {
    return Sample{};
  }
  if (!started_)
  {
    started_ = true;
    start_ms_ = now_ms;
    Sample s;
    s.pressed = true;
    s.x = points_[0].x;
    s.y = points_[0].y;
    return s;
  }
  const Sample s = sample_at(points_, count_, now_ms - start_ms_);
  if (!s.pressed)
  {
    active_ = false;
  }
  return s;
}

// Real finger first, then the replay, then the plain real reading (see touch_replay.h).
Merged merge(const Input &real, Replay &replay, uint32_t now_ms)
{
  Merged m;
  if (real.ok && real.down)
  {
    m.aborted = replay.active();
    replay.abort();
    m.ok = true;
    m.down = true;
    m.x = real.x;
    m.y = real.y;
    return m;
  }
  if (replay.active())
  {
    const Sample s = replay.next(now_ms);
    m.ok = true;
    m.down = s.pressed;
    m.x = s.x;
    m.y = s.y;
    m.finished = !s.pressed;
    return m;
  }
  m.ok = real.ok;
  m.x = real.x;
  m.y = real.y;
  return m;
}

// One controller read through the filter (see touch_replay.h, TouchFilter).
Input TouchFilter::update(ReadOutcome r, bool down, uint16_t x, uint16_t y, uint32_t now_ms)
{
  last_poll_ms_ = now_ms;
  if (r == ReadOutcome::Error)
  {
    if (errors_ < UINT8_MAX)
    {
      ++errors_;
    }
    if (errors_ >= limits_.fail_release_reads)
    {
      last_.ok = false;
      last_.down = false;
    }
    return last_;
  }
  errors_ = 0;
  if (r == ReadOutcome::Frame)
  {
    last_.ok = true;
    last_.down = down;
    if (down)
    {
      last_.x = x;
      last_.y = y;
    }
  }
  return last_;
}

} // namespace touch_replay
