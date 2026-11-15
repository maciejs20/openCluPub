#pragma once

// Background image decoding and dithering logic for the SmartPanel screen background.
// Implements Bayer 4x4 ordered dithering for smooth color transitions on RGB565.
// Pure C++ logic, fully testable natively on PC.

#include <cstdint>
#include <cstddef>

namespace smartpanel_background
{

// Ordered 4x4 Bayer dither matrix.
extern const int kDitherMatrix4x4[4][4];

// Convert a single RGB888 pixel to RGB565 with Bayer 4x4 dither.
inline uint16_t dither_pixel(uint8_t r, uint8_t g, uint8_t b, int x, int y)
{
  int dither_val = kDitherMatrix4x4[y & 3][x & 3];

  int r_new = r + (dither_val >> 1); // dither_val * (8 / 16)
  if (r_new > 255)
  {
    r_new = 255;
  }

  int g_new = g + (dither_val >> 2); // dither_val * (4 / 16)
  if (g_new > 255)
  {
    g_new = 255;
  }

  int b_new = b + (dither_val >> 1); // dither_val * (8 / 16)
  if (b_new > 255)
  {
    b_new = 255;
  }

  return (static_cast<uint16_t>(r_new >> 3) << 11)
       | (static_cast<uint16_t>(g_new >> 2) << 5)
       | static_cast<uint16_t>(b_new >> 3);
}

// Fills a rectangle in dest with a solid 24-bit color converted to RGB565.
// If stride_pixels == 0, stride_pixels defaults to width.
void fill_solid_color(uint16_t *dest, uint32_t rgb24, int width, int height, int stride_pixels = 0);

// Dithers a block of RGB888 source pixels into an RGB565 destination buffer,
// clipping destination coordinates against clip_w and clip_h.
void dither_block(uint16_t *dest, const uint8_t *src_rgb888, int dst_x0, int dst_y0,
                  int block_w, int block_h, int dst_stride_pixels, int clip_w, int clip_h);

// JPEG input callback body (TJpgDec in_func): hands the next up to `len` bytes of `data` (`size` bytes) from
// `offset` to `buf` (skipped when `buf` is null, as TJpgDec asks to skip), advances `offset` and returns the
// count; 0 at the end of the data.  Never reads outside `data`.
size_t read_stream(const uint8_t *data, size_t size, size_t &offset, uint8_t *buf, size_t len);

// Cause of the last failed skin background load (/api/status "skin_bg.error", Z-201).
enum class LoadError : uint8_t
{
  None,         // last load succeeded or none was needed
  NoMemory,     // background, work or JPEG copy buffer not allocated
  ReadFailed,   // JPEG copy from the assets partition failed or did not match the entry CRC
  DecodeFailed, // TJpgDec refused the copied JPEG (prepare, size or decompress)
};

// API text of `e`: "none", "no_memory", "read_failed", "decode_failed".
const char *load_error_code(LoadError e);

// What the loader does after one load attempt of an image skin (Z-201).
enum class AfterAttempt : uint8_t
{
  Ready,  // decoded: publish as the ready background
  Retry,  // failed, attempts left: try again after the retry delay, keep the background not ready
  GiveUp, // failed `max_attempts` times: stop, keep the background not ready, report the error
};

// Decision after attempt number `attempts_done` (1 = first) with result `ok`.
AfterAttempt after_attempt(bool ok, uint8_t attempts_done, uint8_t max_attempts);

// Whether a retry is due: at least `delay_ms` since the failed attempt at `last_ms` (wrapping clock).
bool retry_due(uint32_t now_ms, uint32_t last_ms, uint32_t delay_ms);

} // namespace smartpanel_background
