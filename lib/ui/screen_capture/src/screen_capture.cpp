// Screen image for the web page: header format, run-length pixel code, chunk plan, ETag, display
// state, the pin decision and the paced slice capture (see screen_capture.h).  Pure logic, tested on the PC
// (test/native/ui/test_screen_capture).

#include "screen_capture.h"

#include <cstdio>
#include <cstring>

namespace screen_capture
{

namespace
{

// Writes `v` little-endian at `p` (2 bytes).
void put_u16(uint8_t *p, uint16_t v)
{
  p[0] = static_cast<uint8_t>(v & 0xFFu);
  p[1] = static_cast<uint8_t>(v >> 8);
}

// Writes `v` little-endian at `p` (4 bytes).
void put_u32(uint8_t *p, uint32_t v)
{
  for (int i = 0; i < 4; ++i)
  {
    p[i] = static_cast<uint8_t>((v >> (8 * i)) & 0xFFu);
  }
}

// Reads a little-endian 16-bit value at `p`.
uint16_t get_u16(const uint8_t *p)
{
  return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

// Reads a little-endian 32-bit value at `p`.
uint32_t get_u32(const uint8_t *p)
{
  uint32_t v = 0;
  for (int i = 3; i >= 0; --i)
  {
    v = (v << 8) | p[i];
  }
  return v;
}

// Skips spaces and tabs (the separators of a header list).
const char *skip_space(const char *p)
{
  while (*p == ' ' || *p == '\t')
  {
    ++p;
  }
  return p;
}

// Opaque part of an entity tag: without the weak prefix "W/".  Returns its start; `len` = its length
// up to `end` (exclusive).
const char *opaque_tag(const char *begin, const char *end, size_t &len)
{
  if (end - begin >= 2 && begin[0] == 'W' && begin[1] == '/')
  {
    begin += 2;
  }
  len = static_cast<size_t>(end - begin);
  return begin;
}

// Token limits of the run-length code (screen_capture.h).
constexpr size_t kLiteralMax = kRleLiteralMax;
constexpr size_t kShortRunMin = 2;
constexpr size_t kShortRunMax = 65;
constexpr size_t kLongRunMin = 66;
constexpr size_t kLongRunMax = 16449;
constexpr uint8_t kRunFlag = 0x80;
constexpr uint8_t kLongFlag = 0x40;

// true when pixels `a` and `b` (2 bytes each) are equal.
bool same_pixel(const uint8_t *a, const uint8_t *b)
{
  return a[0] == b[0] && a[1] == b[1];
}

// Number of equal pixels starting at `px` (at least 1), up to `left` and kLongRunMax.
size_t run_length(const uint8_t *px, size_t left)
{
  const size_t limit = left < kLongRunMax ? left : kLongRunMax;
  size_t n = 1;
  while (n < limit && same_pixel(px, px + 2 * n))
  {
    ++n;
  }
  return n;
}

// Writes literal tokens for `count` pixels at `px` (pieces of at most kLiteralMax); returns the new
// output position.  The caller has checked the room (rle_bound).
uint8_t *put_literals(const uint8_t *px, size_t count, uint8_t *out)
{
  while (count > 0)
  {
    const size_t n = count < kLiteralMax ? count : kLiteralMax;
    *out++ = static_cast<uint8_t>(n - 1);
    std::memcpy(out, px, 2 * n);
    out += 2 * n;
    px += 2 * n;
    count -= n;
  }
  return out;
}

// Writes one run token of `n` (kShortRunMin..kLongRunMax) copies of pixel `px`; returns the new
// output position.
uint8_t *put_run(const uint8_t *px, size_t n, uint8_t *out)
{
  if (n <= kShortRunMax)
  {
    *out++ = static_cast<uint8_t>(kRunFlag | (n - kShortRunMin));
  }
  else
  {
    const size_t l = n - kLongRunMin;
    *out++ = static_cast<uint8_t>(kRunFlag | kLongFlag | (l >> 8));
    *out++ = static_cast<uint8_t>(l & 0xFFu);
  }
  *out++ = px[0];
  *out++ = px[1];
  return out;
}

} // namespace

// Writes the 16-byte header: magic, version, format, size, reserved zero, frame number.
void encode_header(const FrameHeader &h, uint8_t (&out)[kHeaderBytes])
{
  std::memcpy(out, kMagic, sizeof(kMagic));
  out[4] = kHeaderVersion;
  out[5] = static_cast<uint8_t>(h.format);
  put_u16(out + 6, h.width);
  put_u16(out + 8, h.height);
  out[10] = static_cast<uint8_t>(h.encoding);
  out[11] = 0;
  put_u32(out + 12, h.seq);
}

// Parses and checks a header; on any mismatch returns false and leaves `out` unchanged.
bool decode_header(const uint8_t *data, size_t len, FrameHeader &out)
{
  if (data == nullptr || len < kHeaderBytes || std::memcmp(data, kMagic, sizeof(kMagic)) != 0)
  {
    return false;
  }
  if (data[4] != kHeaderVersion || data[5] != static_cast<uint8_t>(PixelFormat::Rgb565))
  {
    return false;
  }
  if (data[10] != static_cast<uint8_t>(Encoding::Raw) && data[10] != static_cast<uint8_t>(Encoding::Rle))
  {
    return false;
  }
  FrameHeader h;
  h.format = PixelFormat::Rgb565;
  h.encoding = static_cast<Encoding>(data[10]);
  h.width = get_u16(data + 6);
  h.height = get_u16(data + 8);
  h.seq = get_u32(data + 12);
  if (h.width == 0 || h.height == 0)
  {
    return false;
  }
  out = h;
  return true;
}

namespace
{

// Mean of four RGB565 pixels (little-endian at a, b, c, d) per channel, rounded to nearest.
uint16_t mean4(const uint8_t *a, const uint8_t *b, const uint8_t *c, const uint8_t *d)
{
  const uint16_t p[4] = {get_u16(a), get_u16(b), get_u16(c), get_u16(d)};
  uint32_t r = 0;
  uint32_t g = 0;
  uint32_t bl = 0;
  for (const uint16_t v : p)
  {
    r += v >> 11;
    g += (v >> 5) & 0x3Fu;
    bl += v & 0x1Fu;
  }
  return static_cast<uint16_t>((((r + 2) / 4) << 11) | (((g + 2) / 4) << 5) | ((bl + 2) / 4));
}

} // namespace

// Every output pixel from its 2 x 2 block of two neighbouring full rows.
size_t downscale_2x2(const uint8_t *px, size_t width, size_t rows, uint8_t *out, size_t cap)
{
  const size_t ow = width / 2;
  const size_t oh = rows / 2;
  if (px == nullptr || out == nullptr || ow == 0 || oh == 0 || cap < ow * oh * 2)
  {
    return 0;
  }
  const size_t row_bytes = width * 2;
  for (size_t y = 0; y < oh; ++y)
  {
    const uint8_t *top = px + 2 * y * row_bytes;
    const uint8_t *bottom = top + row_bytes;
    for (size_t x = 0; x < ow; ++x)
    {
      put_u16(out + 2 * (y * ow + x), mean4(top + 4 * x, top + 4 * x + 2, bottom + 4 * x, bottom + 4 * x + 2));
    }
  }
  return ow * oh;
}

// Greedy packing: every run of 2 or more equal pixels becomes a run token (never longer than the
// literal it replaces), the pixels between runs become literal tokens.
size_t rle_encode(const uint8_t *px, size_t count, uint8_t *out, size_t cap)
{
  if (px == nullptr || out == nullptr || count == 0 || cap < rle_bound(count))
  {
    return 0;
  }
  uint8_t *const start = out;
  size_t literal_from = 0;
  size_t i = 0;
  while (i < count)
  {
    const size_t run = run_length(px + 2 * i, count - i);
    if (run < kShortRunMin)
    {
      ++i;
      continue;
    }
    out = put_literals(px + 2 * literal_from, i - literal_from, out);
    out = put_run(px + 2 * i, run, out);
    i += run;
    literal_from = i;
  }
  out = put_literals(px + 2 * literal_from, count - literal_from, out);
  return static_cast<size_t>(out - start);
}


// Splits `total` bytes into chunks of whole rows (see the header for the edge cases).
ChunkPlan plan_chunks(size_t total, size_t row_bytes, uint32_t lines)
{
  ChunkPlan plan;
  plan.total = total;
  if (total == 0)
  {
    return plan;
  }
  // A zero line count or row size cannot split the frame: one chunk of everything.
  size_t chunk = row_bytes * lines;
  if (chunk == 0 || chunk > total)
  {
    chunk = total;
  }
  plan.chunk = chunk;
  plan.count = (total + chunk - 1) / chunk;
  return plan;
}

// Offset and length of one chunk; the last chunk takes what is left.
bool chunk_at(const ChunkPlan &plan, size_t index, size_t &offset, size_t &length)
{
  if (index >= plan.count)
  {
    return false;
  }
  offset = index * plan.chunk;
  const size_t left = plan.total - offset;
  length = left < plan.chunk ? left : plan.chunk;
  return true;
}

// Formats the quoted ETag "<boot id hex>-<frame>" into `out`.
bool format_etag(uint32_t boot_id, uint32_t seq, char *out, size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  const int n = std::snprintf(out, cap, "\"%08lx-%lu\"", static_cast<unsigned long>(boot_id),
                              static_cast<unsigned long>(seq));
  return n > 0 && static_cast<size_t>(n) < cap;
}

// Walks the comma-separated If-None-Match list and compares each tag (weakly) with `etag`.
bool etag_matches(const char *header, const char *etag)
{
  if (header == nullptr || etag == nullptr || etag[0] == '\0')
  {
    return false;
  }
  size_t want_len = 0;
  const char *want = opaque_tag(etag, etag + std::strlen(etag), want_len);
  const char *p = header;
  while (*p != '\0')
  {
    p = skip_space(p);
    const char *end = p;
    // A quoted tag may not contain a comma, so the list splits on commas.
    while (*end != '\0' && *end != ',')
    {
      ++end;
    }
    const char *tail = end;
    while (tail > p && (tail[-1] == ' ' || tail[-1] == '\t'))
    {
      --tail;
    }
    if (tail - p == 1 && *p == '*')
    {
      return true;
    }
    size_t len = 0;
    const char *tag = opaque_tag(p, tail, len);
    if (len == want_len && len > 0 && std::memcmp(tag, want, len) == 0)
    {
      return true;
    }
    p = *end == ',' ? end + 1 : end;
  }
  return false;
}

// Render while no slice is read, hold a render during an open slice, revoke after the limit.
PinStep pin_step(bool slice_open, uint32_t held_ms, uint32_t max_hold_ms)
{
  if (!slice_open)
  {
    return PinStep::Render;
  }
  return held_ms < max_hold_ms ? PinStep::Hold : PinStep::Revoke;
}

// Stop decision of the ui pass: a stopped panel stays stopped; a request waits while a slice is read.
DisplayStopStep display_stop_step(bool requested, bool stopped, bool slice_open)
{
  if (stopped)
  {
    return DisplayStopStep::Stopped;
  }
  if (!requested)
  {
    return DisplayStopStep::Run;
  }
  return slice_open ? DisplayStopStep::Wait : DisplayStopStep::Stop;
}

// Open slice first, then the time budget, otherwise try again.
SliceStart slice_start(bool opened, uint32_t waited_ms, uint32_t budget_ms)
{
  if (opened)
  {
    return SliceStart::Read;
  }
  return waited_ms >= budget_ms ? SliceStart::Timeout : SliceStart::Wait;
}

// Wait for a woken screen: ready on a new frame of a rendering ui, timeout after the budget.
WakeWait wake_wait(bool awake_at_request, bool awake_now, uint32_t seq_at_request, uint32_t seq_now,
                   uint32_t elapsed_ms, uint32_t budget_ms)
{
  if (awake_at_request || (awake_now && seq_now != seq_at_request))
  {
    return WakeWait::Ready;
  }
  return elapsed_ms >= budget_ms ? WakeWait::Timeout : WakeWait::Wait;
}

// Error first (a dead connection is closed at once), then completion, then the time budget.
SendStep send_step(SendAttempt attempt, size_t sent, size_t total, uint32_t elapsed_ms, uint32_t budget_ms)
{
  if (attempt == SendAttempt::Error)
  {
    return SendStep::Failed;
  }
  if (sent >= total)
  {
    return SendStep::Done;
  }
  return elapsed_ms >= budget_ms ? SendStep::TimedOut : SendStep::Continue;
}


// Clips the area to the chunk in preview coordinates (rounded outwards) and clears those pixels.
// Bounding box of two areas, skipping empty ones (see screen_capture.h).
Rect rect_union(const Rect &a, const Rect &b)
{
  const bool a_empty = a.w == 0 || a.h == 0;
  const bool b_empty = b.w == 0 || b.h == 0;
  if (a_empty)
  {
    return b_empty ? Rect{} : b;
  }
  if (b_empty)
  {
    return a;
  }
  const uint32_t x0 = a.x < b.x ? a.x : b.x;
  const uint32_t y0 = a.y < b.y ? a.y : b.y;
  const uint32_t ax1 = static_cast<uint32_t>(a.x) + a.w;
  const uint32_t bx1 = static_cast<uint32_t>(b.x) + b.w;
  const uint32_t ay1 = static_cast<uint32_t>(a.y) + a.h;
  const uint32_t by1 = static_cast<uint32_t>(b.y) + b.h;
  const uint32_t x1 = ax1 > bx1 ? ax1 : bx1;
  const uint32_t y1 = ay1 > by1 ? ay1 : by1;
  const uint32_t w = x1 - x0 > UINT16_MAX ? UINT16_MAX : x1 - x0;
  const uint32_t h = y1 - y0 > UINT16_MAX ? UINT16_MAX : y1 - y0;
  return Rect{static_cast<uint16_t>(x0), static_cast<uint16_t>(y0), static_cast<uint16_t>(w), static_cast<uint16_t>(h)};
}

// Paints black every preview pixel of a downscaled chunk touched by `r` (see screen_capture.h).
size_t cover_half_chunk(uint8_t *half, size_t half_width, size_t first_full_row, size_t full_rows, const Rect &r)
{
  if (half == nullptr || r.w == 0 || r.h == 0)
  {
    return 0;
  }
  const size_t chunk_y0 = first_full_row / 2;
  const size_t chunk_y1 = chunk_y0 + full_rows / 2;
  const size_t x0 = r.x / 2u;
  const size_t x1_raw = (static_cast<size_t>(r.x) + r.w + 1u) / 2u;
  const size_t x1 = x1_raw < half_width ? x1_raw : half_width;
  const size_t y0_raw = r.y / 2u;
  const size_t y1_raw = (static_cast<size_t>(r.y) + r.h + 1u) / 2u;
  const size_t y0 = y0_raw > chunk_y0 ? y0_raw : chunk_y0;
  const size_t y1 = y1_raw < chunk_y1 ? y1_raw : chunk_y1;
  if (x0 >= x1 || y0 >= y1)
  {
    return 0;
  }
  for (size_t y = y0; y < y1; ++y)
  {
    std::memset(half + ((y - chunk_y0) * half_width + x0) * 2u, 0, (x1 - x0) * 2u);
  }
  return (x1 - x0) * (y1 - y0);
}

} // namespace screen_capture
