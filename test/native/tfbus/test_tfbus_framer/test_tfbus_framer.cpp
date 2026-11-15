// Native tests of the TF-Bus framers of lib/tfbus/tfbus_link (IO8, DFM and SmartPanel flavors): the capture vectors
// V1, V2, V14-V25, V28, V29 of the stage 1b task (bytes from docs/tf-bus/) and the synthetic cases (bad XOR, AA AA
// sync, unknown codes, length limit, foreign address, the SmartPanel 1000 ms reset, a module reply, buffer bound).
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_framer
#include <unity.h>

#include <initializer_list>
#include <vector>

#include "tfbus_framer.h"

using namespace tfbus::link;

void setUp() {}
void tearDown() {}

namespace
{

using Bytes = std::vector<uint8_t>;

// Feeds the bytes at time t and returns every frame handed over.
std::vector<Bytes> feed(Framer &f, const Bytes &bytes, uint32_t t = 0)
{
  std::vector<Bytes> frames;
  Frame out;
  for (const uint8_t b : bytes)
  {
    if (f.push(b, t, out))
    {
      frames.emplace_back(out.bytes.begin(), out.bytes.begin() + out.len);
    }
  }
  return frames;
}

// A framer of the flavor with the own address set (used by the SmartPanel filter only).
Framer make(Flavor flavor, uint8_t own)
{
  Framer f(flavor);
  f.set_own_address(own);
  return f;
}

// Checks that exactly one frame came out and that it is `want`.
void assert_one(const std::vector<Bytes> &got, const Bytes &want)
{
  TEST_ASSERT_EQUAL_UINT32(1, got.size());
  TEST_ASSERT_EQUAL_UINT32(want.size(), got[0].size());
  TEST_ASSERT_EQUAL_HEX8_ARRAY(want.data(), got[0].data(), want.size());
}

// Bytes followed by n zeros and a last byte.
Bytes padded(Bytes head, std::size_t zeros, uint8_t last)
{
  head.insert(head.end(), zeros, 0x00);
  head.push_back(last);
  return head;
}

const Bytes kV1{0xAA, 0x0B, 0x04, 0xA5};
const Bytes kV14{0xAA, 0x17, 0xF9, 0x44};
const Bytes kV2{0xAA, 0x00, 0x0F, 0x03, 0x00, 0x01, 0x01, 0x08, 0x01, 0x01, 0x01, 0x00, 0x02, 0x02, 0x10, 0x6A, 0x09,
                0xDC};
const std::vector<Bytes> kRecordFrames{
    {0xAA, 0x0D, 0xF0, 0x06, 0x01, 0x09, 0x01, 0x01, 0x01, 0x58},                    // V15
    {0xAA, 0x0A, 0xF0, 0x06, 0x01, 0x08, 0x01, 0x01, 0x01, 0x5E},                    // V16
    {0xAA, 0x0A, 0xF0, 0x09, 0x01, 0x0F, 0x04, 0x00, 0x01, 0x01, 0x00, 0x00, 0x53},  // V17
    {0xAA, 0x0A, 0xF0, 0x07, 0x01, 0x0B, 0x02, 0x00, 0x01, 0x00, 0x5E},              // V18
    {0xAA, 0x0D, 0xF0, 0x08, 0x01, 0x04, 0x03, 0x00, 0x00, 0x05, 0x00, 0x5C},        // V19
    {0xAA, 0x17, 0xF0, 0x08, 0x01, 0x04, 0x03, 0x00, 0x00, 0x01, 0x00, 0x42},        // V20
    {0xAA, 0x17, 0xF0, 0x09, 0x01, 0x0F, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0x4F},  // V20
    {0xAA, 0x01, 0xF0, 0x0A, 0x02, 0x09, 0x01, 0x01, 0x04, 0x08, 0x01, 0x01, 0x08, 0x5E}};  // V21

// V1: IO8 and DFM hand the STATUS to 11 over (the link filters the address); the SmartPanel only at address 11.
void test_v1_status_every_flavor()
{
  for (const Flavor fl : {Flavor::Io8, Flavor::Dfm, Flavor::SmartPanel})
  {
    Framer f = make(fl, 0x0B);
    assert_one(feed(f, kV1), kV1);
    TEST_ASSERT_EQUAL_UINT8(0, f.count());
  }
  Framer other = make(Flavor::SmartPanel, 0x0C);
  TEST_ASSERT_EQUAL_UINT32(0, feed(other, kV1).size());
}

// V14: GET_VER to 23 in every flavor.
void test_v14_get_ver()
{
  for (const Flavor fl : {Flavor::Io8, Flavor::Dfm, Flavor::SmartPanel})
  {
    Framer f = make(fl, 0x17);
    assert_one(feed(f, kV14), kV14);
  }
}

// V15-V21: record frames pass IO8 and DFM; the SmartPanel does not know 0xF0.
void test_v15_v21_record_frames()
{
  for (const Bytes &rf : kRecordFrames)
  {
    Framer io8(Flavor::Io8);
    assert_one(feed(io8, rf), rf);
    Framer dfm(Flavor::Dfm);
    assert_one(feed(dfm, rf), rf);
    Framer sp = make(Flavor::SmartPanel, rf[1]);
    TEST_ASSERT_EQUAL_UINT32(0, feed(sp, rf).size());
  }
}

// Record code 0x10: DFM only; IO8 does not know it (record code 0xF0 only).
void test_record_code_0x10()
{
  Bytes rf{0xAA, 0x17, 0x10, 0x06, 0x01, 0x09, 0x01, 0x01, 0x01};
  uint8_t x = 0;
  for (const uint8_t b : rf)
  {
    x = static_cast<uint8_t>(x ^ b);
  }
  rf.push_back(x);
  Framer dfm(Flavor::Dfm);
  assert_one(feed(dfm, rf), rf);
  Framer io8(Flavor::Io8);
  TEST_ASSERT_EQUAL_UINT32(0, feed(io8, rf).size());
}

// V22-V25: SmartPanel requests 0x30, 0x31, 0x17, 0x16, 0x18 pass the SmartPanel at 5; IO8 and DFM frame 0x30,
// 0x31 and 0x16 (known list) and drop 0x17 and 0x18.
void test_v22_v25_smartpanel_requests()
{
  const Bytes v22 = padded({0xAA, 0x05, 0x30, 0x09, 0x0A}, 20, 0x9C);
  const Bytes v23 = padded({0xAA, 0x05, 0x31, 0x02, 0x88, 0x13}, 19, 0x07);
  const Bytes v24 =
      padded({0xAA, 0x05, 0x31, 0x13, 0x01, 0x00, 0x02, 0x01, 0x08, 0x00, 0x14, 0x00, 0x00, 0x00, 0x02}, 10, 0x91);
  const Bytes v25a{0xAA, 0x05, 0x17, 0x00, 0x80, 0x00, 0x38};
  const Bytes v25b{0xAA, 0x05, 0x16, 0x00, 0x32, 0x02, 0x00, 0x89};
  const Bytes v25c{0xAA, 0x05, 0x18, 0x00, 0x00, 0x02, 0xB5};
  TEST_ASSERT_EQUAL_UINT32(26, v22.size());
  for (const Bytes &v : {v22, v23, v24, v25a, v25b, v25c})
  {
    Framer sp = make(Flavor::SmartPanel, 0x05);
    assert_one(feed(sp, v), v);
  }
  for (const Flavor fl : {Flavor::Io8, Flavor::Dfm})
  {
    for (const Bytes &v : {v22, v23, v24, v25b})
    {
      Framer f(fl);
      assert_one(feed(f, v), v);
    }
    for (const Bytes &v : {v25a, v25c})
    {
      Framer f(fl);
      TEST_ASSERT_EQUAL_UINT32(0, feed(f, v).size());
    }
  }
}

// V28: STATUS to 7 split by 9.1 and 4.1 ms pauses is one frame in every flavor; SmartPanel polls in the pauses
// (< 1000 ms) keep the buffer.
void test_v28_split_frame()
{
  for (const Flavor fl : {Flavor::Io8, Flavor::Dfm, Flavor::SmartPanel})
  {
    Framer f = make(fl, 0x07);
    TEST_ASSERT_EQUAL_UINT32(0, feed(f, {0xAA, 0x07}, 100).size());
    f.poll(109);
    TEST_ASSERT_EQUAL_UINT32(0, feed(f, {0x04}, 109).size());
    f.poll(113);
    assert_one(feed(f, {0xA9}, 113), {0xAA, 0x07, 0x04, 0xA9});
  }
}

// Z-808: a dimmer reply split by a 1.8 ms pause (house capture, docs/tf-bus/README.md:81, 148) is still one module
// reply (address 0, dropped) in every flavor, and the STATUS after it is found; no byte time-out ends a frame.
void test_split_module_reply_then_status()
{
  for (const Flavor fl : {Flavor::Io8, Flavor::Dfm, Flavor::SmartPanel})
  {
    Framer f = make(fl, 0x07);
    TEST_ASSERT_EQUAL_UINT32(0, feed(f, {0xAA, 0x00, 0x07, 0x01, 0x01}, 100).size());
    f.poll(101);
    TEST_ASSERT_EQUAL_UINT32(0, feed(f, {0x02, 0x10, 0x00, 0x00, 0xBF}, 102).size());
    assert_one(feed(f, {0xAA, 0x07, 0x04, 0xA9}, 110), {0xAA, 0x07, 0x04, 0xA9});
    TEST_ASSERT_EQUAL_UINT32(0, f.xor_errors());
    TEST_ASSERT_EQUAL_UINT32(0, f.count());
  }
}

// V29: FORCEASK collision garbage gives no frame in any flavor; the next STATUS is still found.
void test_v29_collision_garbage()
{
  const Bytes garbage{0xAA, 0x00, 0x01, 0xAB, 0xFC, 0x05, 0xFB, 0xFD, 0xBA, 0x00, 0x01, 0x3F, 0xC1, 0xEB,
                      0xF5, 0xBF, 0x80, 0xE0, 0xFD, 0xFC, 0x01, 0xF8, 0xAB, 0xAB};
  for (const Flavor fl : {Flavor::Io8, Flavor::Dfm, Flavor::SmartPanel})
  {
    Framer f = make(fl, 0x0B);
    TEST_ASSERT_EQUAL_UINT32(0, feed(f, garbage).size());
    assert_one(feed(f, kV1), kV1);
  }
}

// V2: a module reply (address 0) is dropped by every flavor and leaves the buffer empty.
void test_v2_module_reply_dropped()
{
  for (const Flavor fl : {Flavor::Io8, Flavor::Dfm, Flavor::SmartPanel})
  {
    Framer f = make(fl, 0x0B);
    TEST_ASSERT_EQUAL_UINT32(0, feed(f, kV2).size());
    assert_one(feed(f, kV1), kV1);
  }
}

// Bad XOR with an AA inside: IO8 shifts to that AA and finds the frame starting there; DFM clears the whole buffer
// and loses it; the SmartPanel shifts one byte and finds it.
void test_bad_xor_mid_stream()
{
  const Bytes stream{0xAA, 0x0B, 0x04, 0xAA, 0x0C, 0x04, 0xA2};
  const Bytes want{0xAA, 0x0C, 0x04, 0xA2};
  Framer io8(Flavor::Io8);
  assert_one(feed(io8, stream), want);
  Framer dfm(Flavor::Dfm);
  TEST_ASSERT_EQUAL_UINT32(0, feed(dfm, stream).size());
  TEST_ASSERT_EQUAL_UINT8(2, dfm.count());
  Framer sp = make(Flavor::SmartPanel, 0x0C);
  assert_one(feed(sp, stream), want);
  // Plain bad XOR without a further AA: IO8 empties the buffer.
  Framer io8b(Flavor::Io8);
  TEST_ASSERT_EQUAL_UINT32(0, feed(io8b, {0xAA, 0x0B, 0x04, 0xA4}).size());
  TEST_ASSERT_EQUAL_UINT8(0, io8b.count());
}

// SmartPanel own frame with a bad XOR is shifted one byte (not handed over); the rest waits for the next byte.
void test_sp_bad_xor_own_address()
{
  Framer sp = make(Flavor::SmartPanel, 0x0B);
  TEST_ASSERT_EQUAL_UINT32(0, feed(sp, {0xAA, 0x0B, 0x04, 0xA4}).size());
  TEST_ASSERT_EQUAL_UINT8(3, sp.count());
  // The next byte drops the non-AA bytes up to the next AA; the following frame is found.
  assert_one(feed(sp, kV1), kV1);
}

// DFM `AA AA` sync: the sync point is the AA followed by a non-AA byte.  IO8 finds the frame after its XOR shift.
void test_aa_aa_sync()
{
  const Bytes stream{0xAA, 0xAA, 0x0B, 0x04, 0xA5};
  Framer dfm(Flavor::Dfm);
  assert_one(feed(dfm, stream), kV1);
  Framer io8(Flavor::Io8);
  assert_one(feed(io8, stream), kV1);
  // DFM without a sync point keeps only the last two bytes.
  Framer d2(Flavor::Dfm);
  feed(d2, {0x01, 0x02, 0x03, 0x04, 0x05});
  TEST_ASSERT_EQUAL_UINT8(2, d2.count());
  Framer d3(Flavor::Dfm);
  feed(d3, {0xAA, 0xAA, 0xAA});
  TEST_ASSERT_EQUAL_UINT8(2, d3.count());
}

// Unknown codes: IO8 and DFM clear the buffer; the SmartPanel shifts one byte; the frame after is still found.
void test_unknown_code_each_flavor()
{
  const Bytes unknown_io8{0xAA, 0x0B, 0x17, 0xB6};  // 0x17: neither handler nor known list
  const Bytes unknown_dfm{0xAA, 0x0B, 0x03, 0xA2};  // 0x03: not in the 22-entry list
  const Bytes unknown_sp{0xAA, 0x0B, 0x2A, 0x8B};   // 0x2A FORCEASK: not a SmartPanel code
  Framer io8(Flavor::Io8);
  TEST_ASSERT_EQUAL_UINT32(0, feed(io8, unknown_io8).size());
  TEST_ASSERT_EQUAL_UINT8(0, io8.count());
  Framer io8_03(Flavor::Io8);
  assert_one(feed(io8_03, unknown_dfm), unknown_dfm);  // IO8 has a 0x03 handler
  Framer dfm(Flavor::Dfm);
  TEST_ASSERT_EQUAL_UINT32(0, feed(dfm, unknown_dfm).size());
  TEST_ASSERT_EQUAL_UINT8(0, dfm.count());
  Framer sp = make(Flavor::SmartPanel, 0x0B);
  TEST_ASSERT_EQUAL_UINT32(0, feed(sp, unknown_sp).size());
  assert_one(feed(sp, kV1), kV1);
}

// IO8 length limit: a record frame of 30 B (dataCount 26) passes, 31 B (dataCount 27) clears the buffer at byte 4.
void test_length_limit()
{
  for (const Flavor fl : {Flavor::Io8, Flavor::Dfm})
  {
    Bytes ok{0xAA, 0x0B, 0xF0, 26};
    ok.insert(ok.end(), 25, 0x00);
    uint8_t x = 0;
    for (const uint8_t b : ok)
    {
      x = static_cast<uint8_t>(x ^ b);
    }
    ok.push_back(x);
    TEST_ASSERT_EQUAL_UINT32(30, ok.size());
    Framer f(fl);
    assert_one(feed(f, ok), ok);
    Framer g(fl);
    TEST_ASSERT_EQUAL_UINT32(0, feed(g, {0xAA, 0x0B, 0xF0, 27}).size());
    TEST_ASSERT_EQUAL_UINT8(0, g.count());
  }
}

// SmartPanel foreign address: the AA is shifted out (one byte per received byte), broadcast frames pass.
void test_sp_foreign_address()
{
  Framer sp = make(Flavor::SmartPanel, 0x05);
  TEST_ASSERT_EQUAL_UINT32(0, feed(sp, {0xAA, 0x06}).size());
  TEST_ASSERT_EQUAL_UINT8(1, sp.count());
  assert_one(feed(sp, {0xAA, 0xFF, 0x08, 0x5D}), {0xAA, 0xFF, 0x08, 0x5D});
}

// SmartPanel 1000 ms reset: a poll 1000 ms after the last valid frame keeps a partial frame, 1001 ms drops it; the
// time restarts at the reset and at every valid frame.
void test_sp_1000ms_reset()
{
  Framer sp = make(Flavor::SmartPanel, 0x05);
  feed(sp, {0xAA, 0x05}, 900);
  sp.poll(1000);
  TEST_ASSERT_EQUAL_UINT8(2, sp.count());
  sp.poll(1001);
  TEST_ASSERT_EQUAL_UINT8(0, sp.count());
  TEST_ASSERT_EQUAL_UINT32(0, feed(sp, {0x04, 0xAB}, 1002).size());
  assert_one(feed(sp, {0xAA, 0x05, 0x04, 0xAB}, 1500), {0xAA, 0x05, 0x04, 0xAB});
  feed(sp, {0xAA, 0x05}, 2000);
  sp.poll(2500);
  TEST_ASSERT_EQUAL_UINT8(2, sp.count());
  sp.poll(2501);
  TEST_ASSERT_EQUAL_UINT8(0, sp.count());
  // Other flavors ignore poll.
  Framer io8(Flavor::Io8);
  feed(io8, {0xAA, 0x05}, 0);
  io8.poll(5000);
  TEST_ASSERT_EQUAL_UINT8(2, io8.count());
  io8.reset();
  TEST_ASSERT_EQUAL_UINT8(0, io8.count());
}

// The receive buffer holds at most 30 bytes; a long stream of noise never grows any framer past it.
void test_buffer_bound()
{
  RxBuffer rx;
  for (int i = 0; i < 40; ++i)
  {
    rx.append(0xAA);
  }
  TEST_ASSERT_EQUAL_UINT8(30, rx.count);
  for (const Flavor fl : {Flavor::Io8, Flavor::Dfm, Flavor::SmartPanel})
  {
    Framer f = make(fl, 0x0B);
    Frame out;
    uint8_t v = 0x5A;
    for (int i = 0; i < 2000; ++i)
    {
      v = static_cast<uint8_t>(v * 73U + 41U);
      f.push(i % 3 == 0 ? 0xAA : v, 0, out);
      TEST_ASSERT_TRUE(f.count() <= 30);
    }
  }
}

// XOR error count: one per frame dropped for a wrong XOR in every flavor; a good frame, a module reply, an unknown
// code and reset() leave it.
void test_xor_error_count()
{
  const Bytes bad{0xAA, 0x0B, 0x04, 0xA4};
  for (const Flavor fl : {Flavor::Io8, Flavor::Dfm, Flavor::SmartPanel})
  {
    Framer f = make(fl, 0x0B);
    TEST_ASSERT_EQUAL_UINT32(0, f.xor_errors());
    feed(f, kV1);
    feed(f, {0xAA, 0x00, 0x01, 0xAB});
    TEST_ASSERT_EQUAL_UINT32(0, f.xor_errors());
    feed(f, bad);
    TEST_ASSERT_EQUAL_UINT32(1, f.xor_errors());
    f.reset();
    TEST_ASSERT_EQUAL_UINT32(1, f.xor_errors());
    feed(f, bad);
    TEST_ASSERT_EQUAL_UINT32(2, f.xor_errors());
  }
}

}  // namespace

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_v1_status_every_flavor);
  RUN_TEST(test_v14_get_ver);
  RUN_TEST(test_v15_v21_record_frames);
  RUN_TEST(test_record_code_0x10);
  RUN_TEST(test_v22_v25_smartpanel_requests);
  RUN_TEST(test_v28_split_frame);
  RUN_TEST(test_split_module_reply_then_status);
  RUN_TEST(test_v29_collision_garbage);
  RUN_TEST(test_v2_module_reply_dropped);
  RUN_TEST(test_bad_xor_mid_stream);
  RUN_TEST(test_sp_bad_xor_own_address);
  RUN_TEST(test_aa_aa_sync);
  RUN_TEST(test_unknown_code_each_flavor);
  RUN_TEST(test_length_limit);
  RUN_TEST(test_sp_foreign_address);
  RUN_TEST(test_sp_1000ms_reset);
  RUN_TEST(test_buffer_bound);
  RUN_TEST(test_xor_error_count);
  return UNITY_END();
}
