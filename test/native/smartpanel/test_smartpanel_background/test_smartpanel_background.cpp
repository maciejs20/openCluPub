// Native tests for the SmartPanel background module.
// Checks color mapping, solid fill, and ordered dithering thresholds with stride and clipping.
// Run: bash .claude/skills/openclu-coding/test.sh test_smartpanel_background

#include <unity.h>
#include <cstdint>
#include <cstring>
#include "smartpanel_background.h"

void setUp() {}
void tearDown() {}

// Verifies that solid color fill properly converts RGB888 to RGB565 and fills the buffer.
void test_fill_solid_color()
{
  uint16_t buf[100];
  // Fill 10x10 buffer with white (0xffffff) -> should be 0xffff
  smartpanel_background::fill_solid_color(buf, 0xffffff, 10, 10);
  for (int i = 0; i < 100; ++i)
  {
    TEST_ASSERT_EQUAL_UINT16(0xffff, buf[i]);
  }

  // Fill with black (0x000000) -> should be 0x0000
  smartpanel_background::fill_solid_color(buf, 0x000000, 10, 10);
  for (int i = 0; i < 100; ++i)
  {
    TEST_ASSERT_EQUAL_UINT16(0x0000, buf[i]);
  }
}

// Verifies that solid color fill works correctly when stride != width.
void test_fill_solid_color_stride()
{
  uint16_t buf[20 * 10]; // 20 stride, 10 height
  std::memset(buf, 0x55, sizeof(buf));

  // Fill 8x5 region with stride 20
  smartpanel_background::fill_solid_color(buf, 0xffffff, 8, 5, 20);

  for (int y = 0; y < 10; ++y)
  {
    for (int x = 0; x < 20; ++x)
    {
      if (y < 5 && x < 8)
      {
        TEST_ASSERT_EQUAL_UINT16(0xffff, buf[y * 20 + x]);
      }
      else
      {
        TEST_ASSERT_EQUAL_UINT16(0x5555, buf[y * 20 + x]);
      }
    }
  }
}

// Verifies that Bayer 4x4 ordered dithering works according to thresholds.
void test_dither_pixel()
{
  // (0,0) has matrix value 0 -> no dither offset added
  uint16_t p1 = smartpanel_background::dither_pixel(128, 128, 128, 0, 0);
  uint16_t expected_p1 = ((128 >> 3) << 11) | ((128 >> 2) << 5) | (128 >> 3);
  TEST_ASSERT_EQUAL_UINT16(expected_p1, p1);

  // (1,0) has matrix value 8 -> r + 4, g + 2, b + 4
  uint16_t p2 = smartpanel_background::dither_pixel(120, 120, 120, 1, 0);
  uint16_t expected_p2 = (((120 + 4) >> 3) << 11) | (((120 + 2) >> 2) << 5) | ((120 + 4) >> 3);
  TEST_ASSERT_EQUAL_UINT16(expected_p2, p2);
}

// Verifies that dither_block handles stride != width and coordinates clipping.
void test_dither_block_stride_and_clipping()
{
  // Destination: 16x16 buffer, stride 16
  uint16_t dst[16 * 16];
  std::memset(dst, 0, sizeof(dst));

  // Source block: 8x8 block of RGB888 (255, 255, 255)
  uint8_t src[8 * 8 * 3];
  std::memset(src, 255, sizeof(src));

  // Place at (10, 10) in destination with clip bounds (14, 14) -> only 4x4 should be written
  smartpanel_background::dither_block(dst, src, 10, 10, 8, 8, 16, 14, 14);

  for (int y = 0; y < 16; ++y)
  {
    for (int x = 0; x < 16; ++x)
    {
      if (y >= 10 && y < 14 && x >= 10 && x < 14)
      {
        TEST_ASSERT_EQUAL_UINT16(0xffff, dst[y * 16 + x]);
      }
      else
      {
        TEST_ASSERT_EQUAL_UINT16(0x0000, dst[y * 16 + x]);
      }
    }
  }
}

// Main entry point for native unit tests of the smartpanel background module.
// The JPEG input callback hands the data in pieces, never past the end, and skips without copying.
void test_read_stream_bounds_and_skip()
{
  const uint8_t data[5] = {1, 2, 3, 4, 5};
  uint8_t out[8] = {};
  size_t off = 0;
  TEST_ASSERT_EQUAL_UINT32(3, smartpanel_background::read_stream(data, 5, off, out, 3));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(data, out, 3);
  TEST_ASSERT_EQUAL_UINT32(3, off);
  TEST_ASSERT_EQUAL_UINT32(1, smartpanel_background::read_stream(data, 5, off, nullptr, 1));
  TEST_ASSERT_EQUAL_UINT32(4, off);
  std::memset(out, 0, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(1, smartpanel_background::read_stream(data, 5, off, out, 8));
  TEST_ASSERT_EQUAL_UINT8(5, out[0]);
  TEST_ASSERT_EQUAL_UINT8(0, out[1]);
  TEST_ASSERT_EQUAL_UINT32(0, smartpanel_background::read_stream(data, 5, off, out, 8));
  TEST_ASSERT_EQUAL_UINT32(5, off);
  size_t off2 = 0;
  TEST_ASSERT_EQUAL_UINT32(0, smartpanel_background::read_stream(nullptr, 5, off2, out, 8));
}

// API texts of the load errors.
void test_load_error_codes()
{
  using smartpanel_background::LoadError;
  TEST_ASSERT_EQUAL_STRING("none", smartpanel_background::load_error_code(LoadError::None));
  TEST_ASSERT_EQUAL_STRING("no_memory", smartpanel_background::load_error_code(LoadError::NoMemory));
  TEST_ASSERT_EQUAL_STRING("read_failed", smartpanel_background::load_error_code(LoadError::ReadFailed));
  TEST_ASSERT_EQUAL_STRING("decode_failed", smartpanel_background::load_error_code(LoadError::DecodeFailed));
}

// A failed attempt retries until the limit; the attempt equal to the limit gives up; success is always ready.
void test_after_attempt_retry_limit()
{
  using smartpanel_background::AfterAttempt;
  TEST_ASSERT_TRUE(AfterAttempt::Ready == smartpanel_background::after_attempt(true, 1, 3));
  TEST_ASSERT_TRUE(AfterAttempt::Ready == smartpanel_background::after_attempt(true, 3, 3));
  TEST_ASSERT_TRUE(AfterAttempt::Retry == smartpanel_background::after_attempt(false, 1, 3));
  TEST_ASSERT_TRUE(AfterAttempt::Retry == smartpanel_background::after_attempt(false, 2, 3));
  TEST_ASSERT_TRUE(AfterAttempt::GiveUp == smartpanel_background::after_attempt(false, 3, 3));
  TEST_ASSERT_TRUE(AfterAttempt::GiveUp == smartpanel_background::after_attempt(false, 4, 3));
}

// The retry waits the whole delay (boundary: equal = due), also across the clock wrap.
void test_retry_due_boundary_and_wrap()
{
  TEST_ASSERT_FALSE(smartpanel_background::retry_due(1999, 1000, 1000));
  TEST_ASSERT_TRUE(smartpanel_background::retry_due(2000, 1000, 1000));
  TEST_ASSERT_TRUE(smartpanel_background::retry_due(0x00000300u, 0xFFFFFF00u, 1000));
  TEST_ASSERT_FALSE(smartpanel_background::retry_due(0x00000100u, 0xFFFFFF00u, 1000));
}

// Runs every test of this file.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_fill_solid_color);
  RUN_TEST(test_fill_solid_color_stride);
  RUN_TEST(test_dither_pixel);
  RUN_TEST(test_dither_block_stride_and_clipping);
  RUN_TEST(test_read_stream_bounds_and_skip);
  RUN_TEST(test_load_error_codes);
  RUN_TEST(test_after_attempt_retry_limit);
  RUN_TEST(test_retry_due_boundary_and_wrap);
  return UNITY_END();
}
