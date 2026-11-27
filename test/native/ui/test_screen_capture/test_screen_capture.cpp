// Native tests of the screen image logic (lib/ui/screen_capture): header, run-length pixel code, chunk
// plan, ETag, If-None-Match, display state and the pin decision.  pio test -e native
#include <unity.h>

#include <cstring>
#include <string_view>
#include <vector>

#include "etag_match.h"
#include "screen_capture.h"
#include "support/screen_rle_ref.h"

using screen_capture::ChunkPlan;
using screen_capture::DisplayState;
using screen_capture::Encoding;
using screen_capture::FrameHeader;
using screen_capture::PinStep;
using screen_capture::PixelFormat;

// RGB565 value of channels r (0..31), g (0..63), b (0..31).
static uint16_t rgb(unsigned r, unsigned g, unsigned b)
{
  return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

// Unity hooks: no shared state.
void setUp() {}
void tearDown() {}

// The header of an 800 x 480 frame has the documented bytes at the documented offsets.
void test_header_layout_is_little_endian()
{
  FrameHeader h;
  h.width = 800;
  h.height = 480;
  h.seq = 0x01020304u;
  uint8_t out[screen_capture::kHeaderBytes];
  std::memset(out, 0xAA, sizeof(out));
  screen_capture::encode_header(h, out);
  const uint8_t expect[] = {'P', 'S', 'C', 'R', 1, 1, 0x20, 0x03, 0xE0, 0x01, 0, 0, 0x04, 0x03, 0x02, 0x01};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expect, out, sizeof(expect));
}

// Encoding and decoding give back the same header.
void test_header_round_trip()
{
  FrameHeader h;
  h.width = 480;
  h.height = 272;
  h.seq = 4000000000u;
  uint8_t buf[screen_capture::kHeaderBytes];
  screen_capture::encode_header(h, buf);
  FrameHeader back;
  TEST_ASSERT_TRUE(screen_capture::decode_header(buf, sizeof(buf), back));
  TEST_ASSERT_EQUAL_UINT16(480, back.width);
  TEST_ASSERT_EQUAL_UINT16(272, back.height);
  TEST_ASSERT_EQUAL_UINT32(4000000000u, back.seq);
  TEST_ASSERT_TRUE(back.format == PixelFormat::Rgb565);
}

// A short buffer, a foreign magic, another version or format and a zero size are refused without
// touching the output.
void test_header_rejects_bad_input()
{
  FrameHeader h;
  h.width = 800;
  h.height = 480;
  uint8_t good[screen_capture::kHeaderBytes];
  screen_capture::encode_header(h, good);
  FrameHeader out;
  out.seq = 77;
  TEST_ASSERT_FALSE(screen_capture::decode_header(nullptr, 16, out));
  TEST_ASSERT_FALSE(screen_capture::decode_header(good, 15, out));
  uint8_t bad[screen_capture::kHeaderBytes];
  std::memcpy(bad, good, sizeof(bad));
  bad[0] = 'X';
  TEST_ASSERT_FALSE(screen_capture::decode_header(bad, sizeof(bad), out));
  std::memcpy(bad, good, sizeof(bad));
  bad[4] = 2;
  TEST_ASSERT_FALSE(screen_capture::decode_header(bad, sizeof(bad), out));
  std::memcpy(bad, good, sizeof(bad));
  bad[5] = 9;
  TEST_ASSERT_FALSE(screen_capture::decode_header(bad, sizeof(bad), out));
  std::memcpy(bad, good, sizeof(bad));
  bad[6] = bad[7] = 0;
  TEST_ASSERT_FALSE(screen_capture::decode_header(bad, sizeof(bad), out));
  TEST_ASSERT_EQUAL_UINT32(77, out.seq);
}

// The encoding byte at offset 10 goes out and comes back; an unknown encoding is refused.
void test_header_carries_encoding()
{
  FrameHeader h;
  h.width = 800;
  h.height = 480;
  h.encoding = Encoding::Rle;
  uint8_t buf[screen_capture::kHeaderBytes];
  screen_capture::encode_header(h, buf);
  TEST_ASSERT_EQUAL_UINT8(1, buf[10]);
  TEST_ASSERT_EQUAL_UINT8(0, buf[11]);
  FrameHeader back;
  TEST_ASSERT_TRUE(screen_capture::decode_header(buf, sizeof(buf), back));
  TEST_ASSERT_TRUE(back.encoding == Encoding::Rle);
  buf[10] = 2;
  TEST_ASSERT_FALSE(screen_capture::decode_header(buf, sizeof(buf), back));
  TEST_ASSERT_TRUE(back.encoding == Encoding::Rle);
}

namespace
{

// Pixels of the values in `v`, stored as the frame stores them (little-endian words).
std::vector<uint8_t> pixels(const std::vector<uint16_t> &v)
{
  std::vector<uint8_t> out;
  for (const uint16_t p : v)
  {
    out.push_back(static_cast<uint8_t>(p & 0xFFu));
    out.push_back(static_cast<uint8_t>(p >> 8));
  }
  return out;
}

// Packs `px` with a buffer of rle_bound() and returns the code.
std::vector<uint8_t> pack(const std::vector<uint8_t> &px)
{
  const size_t count = px.size() / 2;
  std::vector<uint8_t> out(screen_capture::rle_bound(count));
  const size_t n = screen_capture::rle_encode(px.data(), count, out.data(), out.size());
  out.resize(n);
  return out;
}

// Unpacks `code` into `count` pixels and checks they equal `px`.
void assert_round_trip(const std::vector<uint8_t> &code, const std::vector<uint8_t> &px)
{
  std::vector<uint8_t> back(px.size(), 0xEE);
  TEST_ASSERT_TRUE(screen_capture_ref::rle_decode(code.data(), code.size(), back.data(), px.size() / 2));
  TEST_ASSERT_TRUE(back == px);
}

// Deterministic noise (xorshift32): no two neighbours equal by design of the test, the worst case.
std::vector<uint16_t> noise(size_t count)
{
  std::vector<uint16_t> v;
  uint32_t x = 2463534242u;
  uint16_t last = 0;
  for (size_t i = 0; i < count; ++i)
  {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    uint16_t p = static_cast<uint16_t>(x);
    if (i > 0 && p == last)
    {
      p = static_cast<uint16_t>(p + 1);
    }
    v.push_back(p);
    last = p;
  }
  return v;
}

} // namespace

// One 800-pixel row of one colour is a single long-run token: 0xC0 | (734 >> 8), 734 & 0xFF, pixel.
void test_rle_flat_row_is_one_token()
{
  const std::vector<uint8_t> px = pixels(std::vector<uint16_t>(800, 0x1234));
  const std::vector<uint8_t> code = pack(px);
  const uint8_t expect[] = {0xC2, 0xDE, 0x34, 0x12};
  TEST_ASSERT_EQUAL_UINT(sizeof(expect), code.size());
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expect, code.data(), sizeof(expect));
  assert_round_trip(code, px);
}

// A B B C: literal of one, short run of two, literal of one - exact bytes.
void test_rle_mixed_tokens_exact_bytes()
{
  const std::vector<uint8_t> px = pixels({0x0001, 0x0202, 0x0202, 0x0003});
  const std::vector<uint8_t> code = pack(px);
  const uint8_t expect[] = {0x00, 0x01, 0x00, 0x80, 0x02, 0x02, 0x00, 0x03, 0x00};
  TEST_ASSERT_EQUAL_UINT(sizeof(expect), code.size());
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expect, code.data(), sizeof(expect));
  assert_round_trip(code, px);
}

// Run limits: 65 is the longest short run, 66 the shortest long run, 16449 the longest long run and
// 16450 a long run plus a literal of one.
void test_rle_run_limits()
{
  std::vector<uint8_t> code = pack(pixels(std::vector<uint16_t>(65, 7)));
  const uint8_t short_max[] = {0xBF, 0x07, 0x00};
  TEST_ASSERT_EQUAL_UINT(sizeof(short_max), code.size());
  TEST_ASSERT_EQUAL_UINT8_ARRAY(short_max, code.data(), sizeof(short_max));

  code = pack(pixels(std::vector<uint16_t>(66, 7)));
  const uint8_t long_min[] = {0xC0, 0x00, 0x07, 0x00};
  TEST_ASSERT_EQUAL_UINT(sizeof(long_min), code.size());
  TEST_ASSERT_EQUAL_UINT8_ARRAY(long_min, code.data(), sizeof(long_min));

  code = pack(pixels(std::vector<uint16_t>(16449, 7)));
  const uint8_t long_max[] = {0xFF, 0xFF, 0x07, 0x00};
  TEST_ASSERT_EQUAL_UINT(sizeof(long_max), code.size());
  TEST_ASSERT_EQUAL_UINT8_ARRAY(long_max, code.data(), sizeof(long_max));

  const std::vector<uint8_t> px = pixels(std::vector<uint16_t>(16450, 7));
  code = pack(px);
  const uint8_t over[] = {0xFF, 0xFF, 0x07, 0x00, 0x00, 0x07, 0x00};
  TEST_ASSERT_EQUAL_UINT(sizeof(over), code.size());
  TEST_ASSERT_EQUAL_UINT8_ARRAY(over, code.data(), sizeof(over));
  assert_round_trip(code, px);
}

// Literal limits: 128 different pixels are one token (0x7F), 129 are two (0x7F and 0x00).
void test_rle_literal_limits()
{
  std::vector<uint8_t> px = pixels(noise(128));
  std::vector<uint8_t> code = pack(px);
  TEST_ASSERT_EQUAL_UINT(1 + 256, code.size());
  TEST_ASSERT_EQUAL_UINT8(0x7F, code[0]);
  assert_round_trip(code, px);

  px = pixels(noise(129));
  code = pack(px);
  TEST_ASSERT_EQUAL_UINT(1 + 256 + 1 + 2, code.size());
  TEST_ASSERT_EQUAL_UINT8(0x7F, code[0]);
  TEST_ASSERT_EQUAL_UINT8(0x00, code[257]);
  assert_round_trip(code, px);
}

// Worst cases stay within rle_bound(): noise, and one pixel then a pair repeated (literal, run, ...).
void test_rle_worst_case_within_bound()
{
  std::vector<uint8_t> px = pixels(noise(6400));
  std::vector<uint8_t> code = pack(px);
  TEST_ASSERT_TRUE(code.size() <= screen_capture::rle_bound(6400));
  TEST_ASSERT_EQUAL_UINT(2 * 6400 + 50, code.size());
  assert_round_trip(code, px);

  std::vector<uint16_t> v;
  for (uint16_t i = 0; i < 3000; ++i)
  {
    v.push_back(static_cast<uint16_t>(3 * i));
    v.push_back(static_cast<uint16_t>(3 * i + 1));
    v.push_back(static_cast<uint16_t>(3 * i + 1));
  }
  px = pixels(v);
  code = pack(px);
  TEST_ASSERT_TRUE(code.size() <= screen_capture::rle_bound(v.size()));
  assert_round_trip(code, px);
}

// The bound of a frame packed in chunks: 800 x 480 in 8-row chunks of 6400 pixels (60 calls) is
// 768000 + 3000 + 120 bytes, and noise packed that way fits.
void test_rle_chunked_bound()
{
  TEST_ASSERT_EQUAL_UINT(771120, screen_capture::rle_bound_chunked(384000, 6400));
  TEST_ASSERT_EQUAL_UINT(screen_capture::rle_bound(100), screen_capture::rle_bound_chunked(100, 0));
  TEST_ASSERT_EQUAL_UINT(screen_capture::rle_bound(100), screen_capture::rle_bound_chunked(100, 100));
  TEST_ASSERT_EQUAL_UINT(screen_capture::rle_bound(100) + 2, screen_capture::rle_bound_chunked(100, 99));
  const std::vector<uint8_t> px = pixels(noise(4 * 6400));
  std::vector<uint8_t> out(screen_capture::rle_bound_chunked(4 * 6400, 6400));
  size_t used = 0;
  for (size_t c = 0; c < 4; ++c)
  {
    const size_t n = screen_capture::rle_encode(px.data() + c * 12800, 6400, out.data() + used, out.size() - used);
    TEST_ASSERT_NOT_EQUAL(0, n);
    used += n;
  }
  out.resize(used);
  assert_round_trip(out, px);
}

// 2 x 2 mean per channel, rounded to nearest: a 4 x 2 frame gives 2 x 1 pixels with exact values.
void test_downscale_2x2_mean_per_channel()
{
  // Block 1: white, black, black, black -> r 31/4 = 7.75 -> 8, g 63/4 = 15.75 -> 16, b 8.
  // Block 2: r 1,2,3,4 -> 2.5 -> 3 (round half up); g 10,10,10,11 -> 10.25 -> 10; b 0,0,0,2 -> 0.5 -> 1.
  const std::vector<uint8_t> px = pixels({rgb(31, 63, 31), rgb(0, 0, 0), rgb(1, 10, 0), rgb(2, 10, 0),
                                      rgb(0, 0, 0), rgb(0, 0, 0), rgb(3, 10, 0), rgb(4, 11, 2)});
  uint8_t out[4] = {};
  TEST_ASSERT_EQUAL_UINT(2, screen_capture::downscale_2x2(px.data(), 4, 2, out, sizeof(out)));
  const std::vector<uint8_t> want = pixels({rgb(8, 16, 8), rgb(3, 10, 1)});
  TEST_ASSERT_EQUAL_UINT8_ARRAY(want.data(), out, 4);
}

// A one-pixel line stays visible at half size (dimmed), where taking every second pixel could lose it.
void test_downscale_2x2_keeps_thin_line()
{
  // 4 x 2: black, with a white vertical line in column 1.
  const uint16_t w = rgb(31, 63, 31);
  const std::vector<uint8_t> px = pixels({0, w, 0, 0, 0, w, 0, 0});
  uint8_t out[4] = {};
  TEST_ASSERT_EQUAL_UINT(2, screen_capture::downscale_2x2(px.data(), 4, 2, out, sizeof(out)));
  const std::vector<uint8_t> want = pixels({rgb(16, 32, 16), 0});
  TEST_ASSERT_EQUAL_UINT8_ARRAY(want.data(), out, 4);
}

// An odd last column and row are left out; missing buffers, size below 2 or too little room give 0.
void test_downscale_2x2_odd_size_and_refusals()
{
  const std::vector<uint8_t> px = pixels(std::vector<uint16_t>(15, rgb(1, 2, 3)));
  uint8_t out[4] = {};
  TEST_ASSERT_EQUAL_UINT(2, screen_capture::downscale_2x2(px.data(), 5, 3, out, sizeof(out)));
  const std::vector<uint8_t> want = pixels({rgb(1, 2, 3), rgb(1, 2, 3)});
  TEST_ASSERT_EQUAL_UINT8_ARRAY(want.data(), out, 4);
  TEST_ASSERT_EQUAL_UINT(0, screen_capture::downscale_2x2(nullptr, 4, 2, out, sizeof(out)));
  TEST_ASSERT_EQUAL_UINT(0, screen_capture::downscale_2x2(px.data(), 4, 2, nullptr, sizeof(out)));
  TEST_ASSERT_EQUAL_UINT(0, screen_capture::downscale_2x2(px.data(), 1, 2, out, sizeof(out)));
  TEST_ASSERT_EQUAL_UINT(0, screen_capture::downscale_2x2(px.data(), 4, 1, out, sizeof(out)));
  TEST_ASSERT_EQUAL_UINT(0, screen_capture::downscale_2x2(px.data(), 4, 2, out, 3));
}

// Half preview of 800 x 480 in 8-row chunks: 400 x 240, raw 192 000 B, worst-case code 192 870 B, one
// chunk of room 3 200 B, whole buffer 196 086 B (under 200 KB); the constexpr values match.
void test_half_snapshot_size()
{
  TEST_ASSERT_EQUAL_UINT(400, screen_capture::half_size(800));
  TEST_ASSERT_EQUAL_UINT(240, screen_capture::half_size(480));
  TEST_ASSERT_EQUAL_UINT(192870, screen_capture::rle_bound_chunked(96000, 1600));
  TEST_ASSERT_EQUAL_UINT(3200, screen_capture::half_chunk_bytes(800, 8));
  TEST_ASSERT_EQUAL_UINT(196086, screen_capture::half_snapshot_bytes(800, 480, 8));
  static_assert(screen_capture::half_snapshot_bytes(800, 480, 8) == 196086, "constexpr");
}

// The worst case (noise) of a full 800 x 480 frame, downscaled and packed chunk by chunk as the
// firmware does, fits the code part of the half snapshot and unpacks to the same 96 000 pixels.
void test_half_worst_case_fits_snapshot()
{
  const std::vector<uint8_t> frame = pixels(noise(800 * 480));
  const size_t code_cap = screen_capture::rle_bound_chunked(96000, 1600);
  std::vector<uint8_t> code(code_cap);
  std::vector<uint8_t> half(96000 * 2);
  std::vector<uint8_t> scratch(screen_capture::half_chunk_bytes(800, 8));
  size_t used = 0;
  for (size_t row = 0; row < 480; row += 8)
  {
    const size_t n = screen_capture::downscale_2x2(frame.data() + row * 1600, 800, 8, scratch.data(), scratch.size());
    TEST_ASSERT_EQUAL_UINT(1600, n);
    std::memcpy(half.data() + (row / 2) * 800, scratch.data(), n * 2);
    const size_t c = screen_capture::rle_encode(scratch.data(), n, code.data() + used, code_cap - used);
    TEST_ASSERT_NOT_EQUAL(0, c);
    used += c;
  }
  TEST_ASSERT_TRUE(used <= code_cap);
  std::vector<uint8_t> back(96000 * 2);
  TEST_ASSERT_TRUE(screen_capture_ref::rle_decode(code.data(), used, back.data(), 96000));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(half.data(), back.data(), back.size());
}

// Nothing to pack, a missing buffer or less room than rle_bound() give 0.
void test_rle_encode_refuses()
{
  const std::vector<uint8_t> px = pixels({1, 2, 3});
  uint8_t out[16];
  TEST_ASSERT_EQUAL_UINT(0, screen_capture::rle_encode(px.data(), 0, out, sizeof(out)));
  TEST_ASSERT_EQUAL_UINT(0, screen_capture::rle_encode(nullptr, 3, out, sizeof(out)));
  TEST_ASSERT_EQUAL_UINT(0, screen_capture::rle_encode(px.data(), 3, nullptr, sizeof(out)));
  TEST_ASSERT_EQUAL_UINT(0, screen_capture::rle_encode(px.data(), 3, out, screen_capture::rle_bound(3) - 1));
  TEST_ASSERT_EQUAL_UINT(7, screen_capture::rle_encode(px.data(), 3, out, screen_capture::rle_bound(3)));
}

// A cut token, bytes left over, too many and too few pixels are refused.
void test_rle_decode_refuses_bad_code()
{
  uint8_t out[8];
  const uint8_t run4[] = {0x82, 0x05, 0x00};
  TEST_ASSERT_TRUE(screen_capture_ref::rle_decode(run4, sizeof(run4), out, 4));
  TEST_ASSERT_FALSE(screen_capture_ref::rle_decode(run4, sizeof(run4), out, 3));
  TEST_ASSERT_FALSE(screen_capture_ref::rle_decode(run4, sizeof(run4), out, 5));
  TEST_ASSERT_FALSE(screen_capture_ref::rle_decode(run4, 2, out, 4));
  const uint8_t extra[] = {0x82, 0x05, 0x00, 0x00};
  TEST_ASSERT_FALSE(screen_capture_ref::rle_decode(extra, sizeof(extra), out, 4));
  const uint8_t cut_literal[] = {0x01, 0x05, 0x00, 0x06};
  TEST_ASSERT_FALSE(screen_capture_ref::rle_decode(cut_literal, sizeof(cut_literal), out, 2));
  const uint8_t cut_long[] = {0xC0};
  TEST_ASSERT_FALSE(screen_capture_ref::rle_decode(cut_long, sizeof(cut_long), out, 4));
  TEST_ASSERT_FALSE(screen_capture_ref::rle_decode(nullptr, 0, out, 0));
  TEST_ASSERT_TRUE(screen_capture_ref::rle_decode(run4, 0, out, 0));
}

// 800 x 480 RGB565 = 768000 bytes; 4 lines of 1600 B = 6400 B chunks, exactly 120 of them.
void test_plan_splits_frame_into_equal_chunks()
{
  const size_t total = 800u * 480u * 2u;
  const ChunkPlan plan = screen_capture::plan_chunks(total, 1600, 4);
  TEST_ASSERT_EQUAL_UINT(6400, plan.chunk);
  TEST_ASSERT_EQUAL_UINT(120, plan.count);
  size_t offset = 0;
  size_t length = 0;
  TEST_ASSERT_TRUE(screen_capture::chunk_at(plan, 119, offset, length));
  TEST_ASSERT_EQUAL_UINT(761600, offset);
  TEST_ASSERT_EQUAL_UINT(6400, length);
  TEST_ASSERT_FALSE(screen_capture::chunk_at(plan, 120, offset, length));
}

// Lines that do not divide the height leave a shorter last chunk; the chunks cover the frame once.
void test_plan_last_chunk_is_shorter()
{
  const ChunkPlan plan = screen_capture::plan_chunks(1600 * 10, 1600, 3);
  TEST_ASSERT_EQUAL_UINT(4, plan.count);
  size_t sum = 0;
  size_t offset = 0;
  size_t length = 0;
  for (size_t i = 0; i < plan.count; ++i)
  {
    TEST_ASSERT_TRUE(screen_capture::chunk_at(plan, i, offset, length));
    TEST_ASSERT_EQUAL_UINT(sum, offset);
    sum += length;
  }
  TEST_ASSERT_EQUAL_UINT(1600, length);
  TEST_ASSERT_EQUAL_UINT(16000, sum);
}

// Zero lines, a chunk larger than the frame and an empty frame.
void test_plan_edge_cases()
{
  ChunkPlan plan = screen_capture::plan_chunks(5000, 1600, 0);
  TEST_ASSERT_EQUAL_UINT(1, plan.count);
  TEST_ASSERT_EQUAL_UINT(5000, plan.chunk);
  plan = screen_capture::plan_chunks(5000, 1600, 100);
  TEST_ASSERT_EQUAL_UINT(1, plan.count);
  plan = screen_capture::plan_chunks(0, 1600, 4);
  TEST_ASSERT_EQUAL_UINT(0, plan.count);
  size_t offset = 0;
  size_t length = 0;
  TEST_ASSERT_FALSE(screen_capture::chunk_at(plan, 0, offset, length));
}

// The ETag joins the boot id (8 hex digits) and the frame number, in quotes; a short buffer fails.
void test_etag_format()
{
  char buf[24];
  TEST_ASSERT_TRUE(screen_capture::format_etag(0x0badf00du, 42, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("\"0badf00d-42\"", buf);
  TEST_ASSERT_TRUE(screen_capture::format_etag(0xffffffffu, 4294967295u, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("\"ffffffff-4294967295\"", buf);
  char small[8];
  TEST_ASSERT_FALSE(screen_capture::format_etag(1, 2, small, sizeof(small)));
  TEST_ASSERT_FALSE(screen_capture::format_etag(1, 2, nullptr, 10));
}

// The screen ETag uses the platform If-None-Match compare (etag_match): one tag, a list with spaces, a weak tag, "*"
// and the cases that must not match (an empty view stands for the missing header).
void test_screen_etag_uses_platform_compare()
{
  const char *etag = "\"0badf00d-42\"";
  TEST_ASSERT_TRUE(etag_match::if_none_match("\"0badf00d-42\"", etag));
  TEST_ASSERT_TRUE(etag_match::if_none_match("\"x\", \"0badf00d-42\" ,\"y\"", etag));
  TEST_ASSERT_TRUE(etag_match::if_none_match("W/\"0badf00d-42\"", etag));
  TEST_ASSERT_TRUE(etag_match::if_none_match(" * ", etag));
  TEST_ASSERT_FALSE(etag_match::if_none_match("\"0badf00d-43\"", etag));
  TEST_ASSERT_FALSE(etag_match::if_none_match("\"0badf00d-4\"", etag));
  TEST_ASSERT_FALSE(etag_match::if_none_match("0badf00d-42", etag));
  TEST_ASSERT_FALSE(etag_match::if_none_match("", etag));
  TEST_ASSERT_FALSE(etag_match::if_none_match(",,", etag));
  TEST_ASSERT_FALSE(etag_match::if_none_match(std::string_view{}, etag));
  TEST_ASSERT_FALSE(etag_match::if_none_match("*", ""));
}

// No panel in the image = none; a panel image with a dead driver or ui = failed.
void test_display_state()
{
  TEST_ASSERT_TRUE(screen_capture::display_state(false, false, false) == DisplayState::None);
  TEST_ASSERT_TRUE(screen_capture::display_state(false, true, true) == DisplayState::None);
  TEST_ASSERT_TRUE(screen_capture::display_state(true, true, true) == DisplayState::Ok);
  TEST_ASSERT_TRUE(screen_capture::display_state(true, false, false) == DisplayState::Failed);
  TEST_ASSERT_TRUE(screen_capture::display_state(true, true, false) == DisplayState::Failed);
  TEST_ASSERT_EQUAL_STRING("none", screen_capture::display_state_name(DisplayState::None));
  TEST_ASSERT_EQUAL_STRING("ok", screen_capture::display_state_name(DisplayState::Ok));
  TEST_ASSERT_EQUAL_STRING("failed", screen_capture::display_state_name(DisplayState::Failed));
}

// Without an open slice a render never waits; during an open slice it waits up to the limit.
void test_pin_step()
{
  TEST_ASSERT_TRUE(screen_capture::pin_step(false, 0, 3000) == PinStep::Render);
  TEST_ASSERT_TRUE(screen_capture::pin_step(false, 99999, 3000) == PinStep::Render);
  TEST_ASSERT_TRUE(screen_capture::pin_step(true, 0, 3000) == PinStep::Hold);
  TEST_ASSERT_TRUE(screen_capture::pin_step(true, 2999, 3000) == PinStep::Hold);
  TEST_ASSERT_TRUE(screen_capture::pin_step(true, 3000, 3000) == PinStep::Revoke);
  TEST_ASSERT_TRUE(screen_capture::pin_step(true, 0, 0) == PinStep::Revoke);
}

// Display stop for a restart (Z-581): no request runs, an open slice delays the stop, a stopped panel stays stopped.
void test_display_stop_step()
{
  using screen_capture::DisplayStopStep;
  TEST_ASSERT_TRUE(screen_capture::display_stop_step(false, false, false) == DisplayStopStep::Run);
  TEST_ASSERT_TRUE(screen_capture::display_stop_step(false, false, true) == DisplayStopStep::Run);
  TEST_ASSERT_TRUE(screen_capture::display_stop_step(true, false, false) == DisplayStopStep::Stop);
  TEST_ASSERT_TRUE(screen_capture::display_stop_step(true, false, true) == DisplayStopStep::Wait);
  TEST_ASSERT_TRUE(screen_capture::display_stop_step(true, true, true) == DisplayStopStep::Stopped);
  TEST_ASSERT_TRUE(screen_capture::display_stop_step(false, true, false) == DisplayStopStep::Stopped);
}

// 0.2.8: slices of a paced capture, with the edge cases of zero height and zero or oversized slices.
void test_slice_count_and_pacing()
{
  TEST_ASSERT_EQUAL_UINT32(240, screen_capture::slice_count(480, 2));
  TEST_ASSERT_EQUAL_UINT32(3, screen_capture::slice_count(5, 2));
  TEST_ASSERT_EQUAL_UINT32(1, screen_capture::slice_count(480, 0));
  TEST_ASSERT_EQUAL_UINT32(1, screen_capture::slice_count(480, 480));
  TEST_ASSERT_EQUAL_UINT32(1, screen_capture::slice_count(480, 999));
  TEST_ASSERT_EQUAL_UINT32(0, screen_capture::slice_count(0, 2));
  TEST_ASSERT_EQUAL_UINT32(240, screen_capture::paced_capture_min_ms(480, 2, 1));
  TEST_ASSERT_EQUAL_UINT32(0, screen_capture::paced_capture_min_ms(480, 2, 0));
}

// 0.2.8: a slice opens when the ui is not rendering, also at the budget; otherwise wait, then time out.
void test_slice_start()
{
  using screen_capture::SliceStart;
  TEST_ASSERT_TRUE(screen_capture::slice_start(true, 0, 500) == SliceStart::Read);
  TEST_ASSERT_TRUE(screen_capture::slice_start(true, 500, 500) == SliceStart::Read);
  TEST_ASSERT_TRUE(screen_capture::slice_start(false, 0, 500) == SliceStart::Wait);
  TEST_ASSERT_TRUE(screen_capture::slice_start(false, 499, 500) == SliceStart::Wait);
  TEST_ASSERT_TRUE(screen_capture::slice_start(false, 500, 500) == SliceStart::Timeout);
}

// The service view replaces the SmartPanel view without an uplink address once the AP runs or the outage reaches
// the threshold; never while the uplink is up.
void test_force_service_screen()
{
  TEST_ASSERT_TRUE(screen_capture::force_service_screen(true, false, 0, 60000));
  TEST_ASSERT_FALSE(screen_capture::force_service_screen(false, false, 59999, 60000));
  TEST_ASSERT_TRUE(screen_capture::force_service_screen(false, false, 60000, 60000));
  TEST_ASSERT_FALSE(screen_capture::force_service_screen(true, true, 0, 60000));
  TEST_ASSERT_FALSE(screen_capture::force_service_screen(false, true, 600000, 60000));
}

// Z-35: display and touch hardware checks are skipped when the image has no screen (None);
// a broken screen (Failed) keeps the not-ready status; an OK screen passes the check.
void test_ready_check_hw()
{
  TEST_ASSERT_FALSE(screen_capture::ready_check_hw(DisplayState::None));
  TEST_ASSERT_TRUE(screen_capture::ready_check_hw(DisplayState::Ok));
  TEST_ASSERT_TRUE(screen_capture::ready_check_hw(DisplayState::Failed));
}

// Z-36: backlight channel is offered only when the image was built with a panel.
void test_display_has_backlight()
{
  TEST_ASSERT_FALSE(screen_capture::display_has_backlight(false));
  TEST_ASSERT_TRUE(screen_capture::display_has_backlight(true));
}

// Z-803: the backlight decision is a compile-time constant, so the plugin can gate its backlight code with it.
void test_display_has_backlight_constexpr()
{
  static_assert(!screen_capture::display_has_backlight(false), "no panel: no backlight channel");
  static_assert(screen_capture::display_has_backlight(true), "panel: backlight channel");
  TEST_PASS();
}

// Z-916: the covered area is cleared in preview pixels, rounded outwards, clipped to the chunk and the width.
void test_cover_half_chunk()
{
  // Chunk of full rows 8..15 (preview rows 4..7) of a 16-pixel-wide frame (8 preview pixels per row).
  uint8_t half[8 * 4 * 2];
  std::memset(half, 0xAB, sizeof half);
  // Full x 3..6, y 9..12 -> preview x 1..3, rows 4..6.
  const screen_capture::Rect r{3, 9, 4, 4};
  TEST_ASSERT_EQUAL_size_t(9, screen_capture::cover_half_chunk(half, 8, 8, 8, r));
  for (size_t y = 0; y < 4; ++y)
  {
    for (size_t x = 0; x < 8; ++x)
    {
      const bool covered = y <= 2 && x >= 1 && x <= 3;
      TEST_ASSERT_EQUAL_UINT8(covered ? 0 : 0xAB, half[(y * 8 + x) * 2]);
      TEST_ASSERT_EQUAL_UINT8(covered ? 0 : 0xAB, half[(y * 8 + x) * 2 + 1]);
    }
  }
  // An area above, below or of zero size misses the chunk; one past the right edge is clipped to the width.
  TEST_ASSERT_EQUAL_size_t(0, screen_capture::cover_half_chunk(half, 8, 8, 8, screen_capture::Rect{0, 0, 16, 8}));
  TEST_ASSERT_EQUAL_size_t(0, screen_capture::cover_half_chunk(half, 8, 8, 8, screen_capture::Rect{0, 16, 16, 4}));
  TEST_ASSERT_EQUAL_size_t(0, screen_capture::cover_half_chunk(half, 8, 8, 8, screen_capture::Rect{0, 8, 0, 4}));
  TEST_ASSERT_EQUAL_size_t(0, screen_capture::cover_half_chunk(nullptr, 8, 8, 8, r));
  TEST_ASSERT_EQUAL_size_t(8, screen_capture::cover_half_chunk(half, 8, 8, 8, screen_capture::Rect{12, 0, 40, 32}));
}

// Union of empty areas is empty; an empty area adds nothing to a non-empty one.
void test_rect_union_empty()
{
  const screen_capture::Rect e{};
  const screen_capture::Rect zero_h{5, 5, 10, 0};
  const screen_capture::Rect r{3, 4, 5, 6};
  screen_capture::Rect u = screen_capture::rect_union(e, zero_h);
  TEST_ASSERT_EQUAL_UINT16(0, u.w);
  TEST_ASSERT_EQUAL_UINT16(0, u.h);
  u = screen_capture::rect_union(e, r);
  TEST_ASSERT_TRUE(u.x == 3 && u.y == 4 && u.w == 5 && u.h == 6);
  u = screen_capture::rect_union(r, zero_h);
  TEST_ASSERT_TRUE(u.x == 3 && u.y == 4 && u.w == 5 && u.h == 6);
}

// Disjoint and overlapping areas give their bounding box; a box past 65535 is clamped.
void test_rect_union_disjoint_and_overlapping()
{
  screen_capture::Rect u =
      screen_capture::rect_union(screen_capture::Rect{0, 0, 2, 2}, screen_capture::Rect{10, 20, 5, 5});
  TEST_ASSERT_TRUE(u.x == 0 && u.y == 0 && u.w == 15 && u.h == 25);
  u = screen_capture::rect_union(screen_capture::Rect{4, 4, 10, 10}, screen_capture::Rect{2, 8, 4, 10});
  TEST_ASSERT_TRUE(u.x == 2 && u.y == 4 && u.w == 12 && u.h == 14);
  u = screen_capture::rect_union(screen_capture::Rect{0, 0, 1, 1}, screen_capture::Rect{65535, 65535, 65535, 65535});
  TEST_ASSERT_EQUAL_UINT16(65535, u.w);
  TEST_ASSERT_EQUAL_UINT16(65535, u.h);
}

// The Secret Key line appears after the pin (empty cover at pin time): the widened cover covers the next slice.
void test_cover_after_label_appears()
{
  uint8_t half[8 * 4 * 2];
  std::memset(half, 0xAB, sizeof half);
  const screen_capture::Rect at_pin{};
  const screen_capture::Rect cover = screen_capture::rect_union(at_pin, screen_capture::Rect{3, 9, 4, 4});
  TEST_ASSERT_EQUAL_size_t(9, screen_capture::cover_half_chunk(half, 8, 8, 8, cover));
  TEST_ASSERT_EQUAL_UINT8(0, half[(0 * 8 + 1) * 2]);
}

// Runs all tests of this file.
// 0.1.267: the wait ends on the first new frame of a rendering ui, or at the budget (1500 ms boundary).
void test_wake_wait()
{
  using screen_capture::WakeWait;
  TEST_ASSERT_TRUE(screen_capture::wake_wait(true, true, 5, 5, 0, 1500) == WakeWait::Ready);
  TEST_ASSERT_TRUE(screen_capture::wake_wait(false, false, 5, 5, 0, 1500) == WakeWait::Wait);
  TEST_ASSERT_TRUE(screen_capture::wake_wait(false, true, 5, 5, 1499, 1500) == WakeWait::Wait);
  TEST_ASSERT_TRUE(screen_capture::wake_wait(false, false, 5, 6, 100, 1500) == WakeWait::Wait);
  TEST_ASSERT_TRUE(screen_capture::wake_wait(false, true, 5, 6, 100, 1500) == WakeWait::Ready);
  TEST_ASSERT_TRUE(screen_capture::wake_wait(false, true, 0xFFFFFFFFu, 0, 100, 1500) == WakeWait::Ready);
  TEST_ASSERT_TRUE(screen_capture::wake_wait(false, true, 5, 5, 1500, 1500) == WakeWait::Timeout);
  TEST_ASSERT_TRUE(screen_capture::wake_wait(false, false, 5, 5, 4000, 1500) == WakeWait::Timeout);
  TEST_ASSERT_TRUE(screen_capture::wake_wait(false, true, 5, 6, 1500, 1500) == WakeWait::Ready);
}

// Send decision of the preview response (0.2.7): error wins, the last byte in time is Done, the budget limit
// is reached at exactly budget_ms, a stall within the budget continues.
void test_send_step()
{
  using screen_capture::SendAttempt;
  using screen_capture::SendStep;
  using screen_capture::send_step;
  TEST_ASSERT_EQUAL(static_cast<int>(SendStep::Failed),
                    static_cast<int>(send_step(SendAttempt::Error, 100, 100, 0, 15000)));
  TEST_ASSERT_EQUAL(static_cast<int>(SendStep::Done),
                    static_cast<int>(send_step(SendAttempt::Progress, 100, 100, 15000, 15000)));
  TEST_ASSERT_EQUAL(static_cast<int>(SendStep::Continue),
                    static_cast<int>(send_step(SendAttempt::Progress, 99, 100, 14999, 15000)));
  TEST_ASSERT_EQUAL(static_cast<int>(SendStep::TimedOut),
                    static_cast<int>(send_step(SendAttempt::Progress, 99, 100, 15000, 15000)));
  TEST_ASSERT_EQUAL(static_cast<int>(SendStep::Continue),
                    static_cast<int>(send_step(SendAttempt::Stalled, 0, 100, 1000, 15000)));
  TEST_ASSERT_EQUAL(static_cast<int>(SendStep::TimedOut),
                    static_cast<int>(send_step(SendAttempt::Stalled, 0, 100, 15001, 15000)));
}

// Runs every test of the screen capture logic.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_header_layout_is_little_endian);
  RUN_TEST(test_header_round_trip);
  RUN_TEST(test_header_rejects_bad_input);
  RUN_TEST(test_header_carries_encoding);
  RUN_TEST(test_rle_flat_row_is_one_token);
  RUN_TEST(test_rle_mixed_tokens_exact_bytes);
  RUN_TEST(test_rle_run_limits);
  RUN_TEST(test_rle_literal_limits);
  RUN_TEST(test_rle_worst_case_within_bound);
  RUN_TEST(test_rle_chunked_bound);
  RUN_TEST(test_rle_encode_refuses);
  RUN_TEST(test_rle_decode_refuses_bad_code);
  RUN_TEST(test_plan_splits_frame_into_equal_chunks);
  RUN_TEST(test_plan_last_chunk_is_shorter);
  RUN_TEST(test_plan_edge_cases);
  RUN_TEST(test_etag_format);
  RUN_TEST(test_screen_etag_uses_platform_compare);
  RUN_TEST(test_display_state);
  RUN_TEST(test_pin_step);
  RUN_TEST(test_display_stop_step);
  RUN_TEST(test_slice_count_and_pacing);
  RUN_TEST(test_slice_start);
  RUN_TEST(test_ready_check_hw);
  RUN_TEST(test_force_service_screen);
  RUN_TEST(test_display_has_backlight);
  RUN_TEST(test_display_has_backlight_constexpr);
  RUN_TEST(test_downscale_2x2_mean_per_channel);
  RUN_TEST(test_downscale_2x2_keeps_thin_line);
  RUN_TEST(test_downscale_2x2_odd_size_and_refusals);
  RUN_TEST(test_half_snapshot_size);
  RUN_TEST(test_half_worst_case_fits_snapshot);
  RUN_TEST(test_wake_wait);
  RUN_TEST(test_send_step);
  RUN_TEST(test_cover_half_chunk);
  RUN_TEST(test_rect_union_empty);
  RUN_TEST(test_rect_union_disjoint_and_overlapping);
  RUN_TEST(test_cover_after_label_appears);
  return UNITY_END();
}
