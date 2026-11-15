// Background image decoding and dithering logic for the SmartPanel screen background.
// Implements Bayer 4x4 ordered dithering for smooth color transitions on RGB565.

#include "smartpanel_background.h"
#include <cstring>

namespace smartpanel_background
{

// Bayer 4x4 ordered-dither thresholds 0..15 (each once).  dither_pixel() adds them scaled to the channel step of
// RGB565: >> 1 (0..7) for the 5-bit red and blue channels, >> 2 (0..3) for the 6-bit green channel.
const int kDitherMatrix4x4[4][4] = {
    {  0,  8,  2, 10 },
    { 12,  4, 14,  6 },
    {  3, 11,  1,  9 },
    { 15,  7, 13,  5 }
};

// Fills a rectangle in dest with a solid 24-bit color converted to RGB565.
void fill_solid_color(uint16_t *dest, uint32_t rgb24, int width, int height, int stride_pixels)
{
  if (dest == nullptr || width <= 0 || height <= 0)
  {
    return;
  }
  if (stride_pixels <= 0)
  {
    stride_pixels = width;
  }

  const uint8_t r = static_cast<uint8_t>((rgb24 >> 16) & 0xff);
  const uint8_t g = static_cast<uint8_t>((rgb24 >> 8) & 0xff);
  const uint8_t b = static_cast<uint8_t>(rgb24 & 0xff);

  const uint16_t rgb565 = (static_cast<uint16_t>(r >> 3) << 11)
                        | (static_cast<uint16_t>(g >> 2) << 5)
                        | static_cast<uint16_t>(b >> 3);

  for (int y = 0; y < height; ++y)
  {
    uint16_t *row = dest + y * stride_pixels;
    for (int x = 0; x < width; ++x)
    {
      row[x] = rgb565;
    }
  }
}

// Dithers a block of RGB888 source pixels into an RGB565 destination buffer,
// clipping destination coordinates against clip_w and clip_h.
void dither_block(uint16_t *dest, const uint8_t *src_rgb888, int dst_x0, int dst_y0,
                  int block_w, int block_h, int dst_stride_pixels, int clip_w, int clip_h)
{
  if (dest == nullptr || src_rgb888 == nullptr || block_w <= 0 || block_h <= 0 ||
      dst_stride_pixels <= 0 || clip_w <= 0 || clip_h <= 0)
  {
    return;
  }

  for (int dy = 0; dy < block_h; ++dy)
  {
    const int y = dst_y0 + dy;
    if (y < 0 || y >= clip_h)
    {
      continue;
    }
    uint16_t *dst_row = dest + y * dst_stride_pixels;
    for (int dx = 0; dx < block_w; ++dx)
    {
      const int x = dst_x0 + dx;
      if (x < 0 || x >= clip_w)
      {
        continue;
      }
      const int src_idx = (dy * block_w + dx) * 3;
      const uint8_t r = src_rgb888[src_idx];
      const uint8_t g = src_rgb888[src_idx + 1];
      const uint8_t b = src_rgb888[src_idx + 2];
      dst_row[x] = dither_pixel(r, g, b, x, y);
    }
  }
}

// Copies (or skips) the next bytes of the stream; the count is limited by what is left after `offset`.
size_t read_stream(const uint8_t *data, size_t size, size_t &offset, uint8_t *buf, size_t len)
{
  if (data == nullptr || offset >= size)
  {
    return 0;
  }
  const size_t rem = size - offset;
  const size_t n = len < rem ? len : rem;
  if (buf != nullptr)
  {
    std::memcpy(buf, data + offset, n);
  }
  offset += n;
  return n;
}

// Fixed API texts of the load errors.
const char *load_error_code(LoadError e)
{
  switch (e)
  {
  case LoadError::None:
    return "none";
  case LoadError::NoMemory:
    return "no_memory";
  case LoadError::ReadFailed:
    return "read_failed";
  case LoadError::DecodeFailed:
    return "decode_failed";
  }
  return "none";
}

// Success is always ready; a failure retries until `max_attempts` attempts were made.
AfterAttempt after_attempt(bool ok, uint8_t attempts_done, uint8_t max_attempts)
{
  if (ok)
  {
    return AfterAttempt::Ready;
  }
  return attempts_done < max_attempts ? AfterAttempt::Retry : AfterAttempt::GiveUp;
}

// Unsigned difference: correct across the wrap of the millisecond clock.
bool retry_due(uint32_t now_ms, uint32_t last_ms, uint32_t delay_ms)
{
  return now_ms - last_ms >= delay_ms;
}

} // namespace smartpanel_background
