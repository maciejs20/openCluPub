// Native tests of the TF-Bus link library (lib/tfbus/tfbus_link): the request tables of the three module flavors,
// the XOR, the reply builders (vectors V2, V3, V10, V11, V13, V26, V27 of the stage 1b task, bytes from the house
// bus capture docs/tf-bus/), the record iterator (V15-V21 and its bound rule) and the capture streams V30 (steady
// polling) and V31 (CLU restart) through the framers and links (capture_vectors.h, tools/tfbus-sniff/make_vectors.py).
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_link
#include <unity.h>

#include <algorithm>
#include <initializer_list>
#include <map>
#include <vector>

#include "capture_vectors.h"
#include "tfbus_codes.h"
#include "tfbus_framer.h"
#include "tfbus_link.h"
#include "tfbus_records.h"
#include "tfbus_reply.h"
#include "tfbus_xor.h"

using namespace tfbus::link;

void setUp() {}
void tearDown() {}

namespace
{

// Serial numbers of the capture: SmartPanel 250006139, IO8 330003784, MINI 537000145.
constexpr uint32_t kSnSmartPanel = 250006139;
constexpr uint32_t kSnIo8 = 330003784;
constexpr uint32_t kSnMini = 537000145;

// Checks that the frame holds exactly the expected bytes (length and content) and zeros past its end.
void assert_frame(const Frame &f, std::initializer_list<uint8_t> expected)
{
  const std::vector<uint8_t> want(expected);
  TEST_ASSERT_EQUAL_UINT8(want.size(), f.len);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(want.data(), f.bytes.data(), want.size());
  for (std::size_t i = f.len; i < f.bytes.size(); ++i)
  {
    TEST_ASSERT_EQUAL_HEX8(0, f.bytes[i]);
  }
}

// The tables hold the lengths of the task facts; a missing code gives -1.
void test_tables_lengths()
{
  TEST_ASSERT_EQUAL_INT(5, table_len(kIo8Handlers, 0x02));
  TEST_ASSERT_EQUAL_INT(3, table_len(kIo8Handlers, 0xFD));
  TEST_ASSERT_EQUAL_INT(-1, table_len(kIo8Handlers, 0x30));
  TEST_ASSERT_EQUAL_INT(22, table_len(kKnownList, 0x31));
  TEST_ASSERT_EQUAL_INT(21, table_len(kKnownList, 0xFB));
  TEST_ASSERT_EQUAL_INT(4, table_len(kKnownList, 0x16));
  TEST_ASSERT_EQUAL_INT(-1, table_len(kKnownList, 0x03));
  TEST_ASSERT_EQUAL_INT(8, table_len(kSmartPanelCodes, 0x03));
  TEST_ASSERT_EQUAL_INT(-1, table_len(kSmartPanelCodes, 0x2A));
}


// XOR of nothing is 0; xor_ok checks the last byte and refuses an empty frame.
void test_xor()
{
  const uint8_t status[] = {0xAA, 0x0B, 0x04, 0xA5};
  TEST_ASSERT_EQUAL_HEX8(0, xor_of(status, 0));
  TEST_ASSERT_EQUAL_HEX8(0xA5, xor_of(status, 3));
  TEST_ASSERT_TRUE(xor_ok(status, 4));
  const uint8_t bad[] = {0xAA, 0x0B, 0x04, 0xA4};
  TEST_ASSERT_FALSE(xor_ok(bad, 4));
  TEST_ASSERT_FALSE(xor_ok(status, 0));
}

// V3: ACK and NACK.
void test_ack_nack()
{
  Frame f;
  build_ack(f);
  assert_frame(f, {0xAA, 0x00, 0x01, 0xAB});
  build_nack(f);
  assert_frame(f, {0xAA, 0x00, 0x00, 0xAA});
}

// V2: the IO8 status reply from DI 08, DO 00, supply 0x096A.
void test_records_io8_status()
{
  RecordReply r;
  const uint8_t di = 0x08;
  const uint8_t dout = 0x00;
  const uint8_t volt[] = {0x6A, 0x09};
  TEST_ASSERT_TRUE(r.add(0x00, 1, 1, &di));
  TEST_ASSERT_TRUE(r.add(0x01, 1, 1, &dout));
  TEST_ASSERT_TRUE(r.add(0x02, 2, 0x10, volt));
  TEST_ASSERT_EQUAL_UINT8(3, r.count());
  assert_frame(r.finish(), {0xAA, 0x00, 0x0F, 0x03, 0x00, 0x01, 0x01, 0x08, 0x01, 0x01, 0x01, 0x00, 0x02, 0x02, 0x10,
                            0x6A, 0x09, 0xDC});
}

// An empty record reply is `AA 00 02 00 XOR`; finish after more records rewrites L and XOR.
void test_records_empty_and_refinish()
{
  RecordReply r;
  assert_frame(r.finish(), {0xAA, 0x00, 0x02, 0x00, 0xA8});
  const uint8_t v = 0x05;
  r.add(0x00, 1, 1, &v);
  assert_frame(r.finish(), {0xAA, 0x00, 0x06, 0x01, 0x00, 0x01, 0x01, 0x05, 0xA8});
}

// Z-840: 0x0B only with byte_nr 3 (`AA 00 08 01 0B 03 00 idx lo hi X`), 0x0D only with byte_nr 2; a refused
// record adds nothing.
void test_records_onewire_rules()
{
  const uint8_t v[] = {0x02, 0x34, 0x12};
  RecordReply r;
  TEST_ASSERT_FALSE(r.add(0x0B, 2, 0, v));
  TEST_ASSERT_EQUAL_UINT8(0, r.count());
  TEST_ASSERT_TRUE(r.add(0x0B, 3, 0, v));
  assert_frame(r.finish(), {0xAA, 0x00, 0x08, 0x01, 0x0B, 0x03, 0x00, 0x02, 0x34, 0x12, 0x8F});
  const uint8_t st[] = {0x02, 0x03};
  RecordReply s;
  TEST_ASSERT_FALSE(s.add(0x0D, 3, 0, v));
  TEST_ASSERT_TRUE(s.add(0x0D, 2, 0, st));
  TEST_ASSERT_EQUAL_UINT8(1, s.count());
}

// Z-840, Z-850: 0x01 with byte_nr at most 1; 0x02 only with bit_nr from 8 (12 is used by the CLU after a log line).
void test_records_output_analog_rules()
{
  const uint8_t d[] = {0x01, 0x02};
  RecordReply r;
  TEST_ASSERT_FALSE(r.add(0x01, 2, 0, d));
  TEST_ASSERT_TRUE(r.add(0x01, 1, 1, d));
  TEST_ASSERT_FALSE(r.add(0x02, 2, 4, d));
  TEST_ASSERT_FALSE(r.add(0x02, 2, 7, d));
  TEST_ASSERT_FALSE(r.add(0x02, 2, 0, d));
  TEST_ASSERT_TRUE(r.add(0x02, 2, 8, d));
  TEST_ASSERT_TRUE(r.add(0x02, 2, 12, d));
  TEST_ASSERT_TRUE(r.add(0x02, 2, 16, d));
  TEST_ASSERT_EQUAL_UINT8(4, r.count());
}

// Z-840: the record that would make the frame 31 B is refused and leaves frame and count unchanged.
void test_records_full_frame_unchanged()
{
  const uint8_t data[24] = {};
  RecordReply r;
  TEST_ASSERT_TRUE(r.add(0x10, 20, 0, data));
  const Frame before = r.finish();
  TEST_ASSERT_EQUAL_UINT8(28, before.len);
  TEST_ASSERT_FALSE(r.add(0x00, 0, 0, data));
  TEST_ASSERT_EQUAL_UINT8(1, r.count());
  const Frame after = r.finish();
  TEST_ASSERT_EQUAL_UINT8(before.len, after.len);
  TEST_ASSERT_TRUE(before.bytes == after.bytes);
}

// The 31-B rule: a record giving a 30-B frame is kept, one giving 31 B is left out, a smaller one after it still
// fits.
void test_records_limit()
{
  const uint8_t data[24] = {};
  RecordReply r;
  // 5 (header, count, XOR) + 3 + 22 = 30 B: kept.
  TEST_ASSERT_TRUE(r.add(0x10, 22, 0, data));
  TEST_ASSERT_EQUAL_UINT8(30, r.finish().len);
  // One more empty record would make 33 B: left out.
  TEST_ASSERT_FALSE(r.add(0x00, 0, 0, data));
  RecordReply s;
  // 5 + 3 + 23 = 31 B: left out; then 5 + 3 + 0 = 8 B: kept.
  TEST_ASSERT_FALSE(s.add(0x10, 23, 0, data));
  TEST_ASSERT_TRUE(s.add(0x00, 0, 0, data));
  TEST_ASSERT_EQUAL_UINT8(1, s.count());
  TEST_ASSERT_EQUAL_UINT8(8, s.finish().len);
}

// V10: the DFM hub record reply to SETLOCADDR.
void test_hub_record()
{
  Frame f;
  build_hub_record(kSnMini, f);
  assert_frame(f, {0xAA, 0x00, 0x0A, 0x01, 0x0C, 0x05, 0x00, 0xD1, 0xF8, 0x01, 0x20, 0x01, 0xA1});
}

// V11: SEEK replies with the production identities of the capture (SP 6.1.8 has fwApiVer 06).
void test_seek_reply()
{
  Frame f;
  Identity sp618 = kIdentitySmartPanel;
  sp618.fw_api_ver = 0x06;
  build_seek_reply(kSnSmartPanel, sp618, f);
  assert_frame(f, {0xAA, 0x00, 0x08, 0x7B, 0xCA, 0xE6, 0x0E, 0x03, 0x03, 0x06, 0xFD});
  build_seek_reply(kSnIo8, kIdentityIo8, f);
  assert_frame(f, {0xAA, 0x00, 0x08, 0x48, 0x75, 0xAB, 0x13, 0x1E, 0x02, 0x02, 0x39});
  build_seek_reply(kSnMini, kIdentityMini, f);
  assert_frame(f, {0xAA, 0x00, 0x08, 0xD1, 0xF8, 0x01, 0x20, 0x37, 0x02, 0x01, 0x9E});
  build_seek_reply(kSnSmartPanel, kIdentitySmartPanel, f);
  TEST_ASSERT_EQUAL_HEX8(0x07, f.bytes[9]);
}

// V13: GET_VER replies; the production SmartPanel 6.1.8 reply too.
void test_version()
{
  Frame f;
  build_version(kIdentityIo8, f);
  assert_frame(f, {0xAA, 0x00, 0x04, 0x02, 0x00, 0x02, 0xAE});
  build_version(kIdentityMini, f);
  assert_frame(f, {0xAA, 0x00, 0x05, 0x01, 0x01, 0x0A, 0x02, 0xA7});
  build_version(kIdentitySmartPanel, f);
  assert_frame(f, {0xAA, 0x00, 0x04, 0x07, 0x00, 0x06, 0xAF});
  Identity sp618 = kIdentitySmartPanel;
  sp618.ver[0] = 0x06;
  sp618.ver[1] = 0x01;
  sp618.ver[2] = 0x08;
  build_version(sp618, f);
  assert_frame(f, {0xAA, 0x00, 0x04, 0x06, 0x01, 0x08, 0xA1});
}

// The serial reply (request 0x05) of the MINI.
void test_serial()
{
  Frame f;
  build_serial(kSnMini, f);
  assert_frame(f, {0xAA, 0x00, 0x05, 0xD1, 0xF8, 0x01, 0x20, 0xA7});
}

// V26 (SP block reply) and the V27 1WIRE_DISC replies through the data builder.
void test_data_replies()
{
  Frame f;
  const uint8_t block[] = {0x10, 0x00, 0x10, 0x00, 0xE2, 0x00, 0x0F, 0x00, 0x00, 0x00, 0x00, 0xA0, 0x04};
  TEST_ASSERT_TRUE(build_data(block, sizeof(block), f));
  assert_frame(f, {0xAA, 0x00, 0x0E, 0x10, 0x00, 0x10, 0x00, 0xE2, 0x00, 0x0F, 0x00, 0x00, 0x00, 0x00, 0xA0, 0x04,
                   0xED});
  const uint8_t ow0[] = {0x00, 0x03, 0x28, 0x51, 0x84, 0x5F, 0x03, 0x00, 0x00, 0x75};
  TEST_ASSERT_TRUE(build_data(ow0, sizeof(ow0), f));
  assert_frame(f, {0xAA, 0x00, 0x0B, 0x00, 0x03, 0x28, 0x51, 0x84, 0x5F, 0x03, 0x00, 0x00, 0x75, 0x76});
  const uint8_t ow1[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  TEST_ASSERT_TRUE(build_data(ow1, sizeof(ow1), f));
  assert_frame(f, {0xAA, 0x00, 0x0B, 0x01, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xA3});
}

// The data reply limit: 26 data bytes give 30 B (kept), 27 give 31 B (refused, empty frame).
void test_data_limit()
{
  const uint8_t data[27] = {};
  Frame f;
  TEST_ASSERT_TRUE(build_data(data, 26, f));
  TEST_ASSERT_EQUAL_UINT8(30, f.len);
  TEST_ASSERT_FALSE(build_data(data, 27, f));
  TEST_ASSERT_EQUAL_UINT8(0, f.len);
}

// The DL broadcast of a module: group little endian, event, XOR.
void test_dl_broadcast()
{
  Frame f;
  build_dl_broadcast(0x0201, 0x05, f);
  assert_frame(f, {0xAA, 0xFF, 0xF1, 0x01, 0x02, 0x05, 0xAA ^ 0xFF ^ 0xF1 ^ 0x01 ^ 0x02 ^ 0x05});
}

// Frame accessors: address, code, payload and the payload length of a short frame.
void test_frame_accessors()
{
  Frame f;
  TEST_ASSERT_EQUAL_UINT8(0, f.payload_len());
  f.bytes = {0xAA, 0x0B, 0x04, 0xA5};
  f.len = 4;
  TEST_ASSERT_EQUAL_HEX8(0x0B, f.addr());
  TEST_ASSERT_EQUAL_HEX8(0x04, f.code());
  TEST_ASSERT_EQUAL_UINT8(0, f.payload_len());
  TEST_ASSERT_EQUAL_HEX8(0xA5, f.payload()[0]);
}


// A frame holding the bytes.
Frame frame_of(std::initializer_list<uint8_t> bytes)
{
  Frame f;
  for (const uint8_t b : bytes)
  {
    f.bytes[f.len++] = b;
  }
  return f;
}

// Walks the frame and checks each record against {type, byte_nr, bit_nr, data…} lists; then the iterator ends.
void assert_records(const Frame &f, std::initializer_list<std::initializer_list<uint8_t>> want)
{
  RecordIterator it(f);
  Record r{};
  for (const auto &w : want)
  {
    const std::vector<uint8_t> v(w);
    TEST_ASSERT_TRUE(it.next(r));
    TEST_ASSERT_EQUAL_HEX8(v[0], r.type);
    TEST_ASSERT_EQUAL_UINT8(v[1], r.byte_nr);
    TEST_ASSERT_EQUAL_UINT8(v[2], r.bit_nr);
    TEST_ASSERT_EQUAL_UINT32(v.size() - 3, r.byte_nr);
    if (r.byte_nr > 0)
    {
      TEST_ASSERT_EQUAL_HEX8_ARRAY(v.data() + 3, r.data, r.byte_nr);
    }
  }
  TEST_ASSERT_FALSE(it.next(r));
  TEST_ASSERT_FALSE(it.next(r));
}

// V15-V20: one record per frame (SET_OUT_OFF, SET_OUT_ON, SET_SM_GROUP, SET_VOLTAGE_TYPE, SET_INERTIA).
void test_records_single()
{
  assert_records(frame_of({0xAA, 0x0D, 0xF0, 0x06, 0x01, 0x09, 0x01, 0x01, 0x01, 0x58}), {{0x09, 1, 1, 0x01}});
  assert_records(frame_of({0xAA, 0x0A, 0xF0, 0x06, 0x01, 0x08, 0x01, 0x01, 0x01, 0x5E}), {{0x08, 1, 1, 0x01}});
  assert_records(frame_of({0xAA, 0x0A, 0xF0, 0x09, 0x01, 0x0F, 0x04, 0x00, 0x01, 0x01, 0x00, 0x00, 0x53}),
                 {{0x0F, 4, 0, 0x01, 0x01, 0x00, 0x00}});
  assert_records(frame_of({0xAA, 0x0A, 0xF0, 0x07, 0x01, 0x0B, 0x02, 0x00, 0x01, 0x00, 0x5E}),
                 {{0x0B, 2, 0, 0x01, 0x00}});
  assert_records(frame_of({0xAA, 0x0D, 0xF0, 0x08, 0x01, 0x04, 0x03, 0x00, 0x00, 0x05, 0x00, 0x5C}),
                 {{0x04, 3, 0, 0x00, 0x05, 0x00}});
  assert_records(frame_of({0xAA, 0x17, 0xF0, 0x08, 0x01, 0x04, 0x03, 0x00, 0x00, 0x01, 0x00, 0x42}),
                 {{0x04, 3, 0, 0x00, 0x01, 0x00}});
  assert_records(frame_of({0xAA, 0x17, 0xF0, 0x09, 0x01, 0x0F, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0x4F}),
                 {{0x0F, 4, 0, 0x01, 0x00, 0x00, 0x00}});
}

// V21: two records in one frame (dataCount 0x0A = 2 + 4 + 4).
void test_records_two()
{
  assert_records(frame_of({0xAA, 0x01, 0xF0, 0x0A, 0x02, 0x09, 0x01, 0x01, 0x04, 0x08, 0x01, 0x01, 0x08, 0x5E}),
                 {{0x09, 1, 1, 0x04}, {0x08, 1, 1, 0x08}});
}

// Bound rule: cnt above the records present stops at the XOR byte; a byte_nr running into the XOR stops the walk
// with the earlier records kept; cnt 0 and a frame without records give nothing; a record ending exactly before the
// XOR is kept.
void test_records_bounds()
{
  // cnt 3, two records that end exactly before the XOR.
  assert_records(frame_of({0xAA, 0x01, 0xF0, 0x0A, 0x03, 0x09, 0x01, 0x01, 0x04, 0x08, 0x01, 0x01, 0x08, 0x5F}),
                 {{0x09, 1, 1, 0x04}, {0x08, 1, 1, 0x08}});
  // Second record says 2 data bytes but only 1 is left before the XOR.
  assert_records(frame_of({0xAA, 0x01, 0xF0, 0x0A, 0x02, 0x09, 0x01, 0x01, 0x04, 0x08, 0x02, 0x01, 0x08, 0x5D}),
                 {{0x09, 1, 1, 0x04}});
  // First record too long already.
  assert_records(frame_of({0xAA, 0x01, 0xF0, 0x06, 0x01, 0x09, 0x02, 0x01, 0x04, 0x00}), {});
  // cnt 0.
  assert_records(frame_of({0xAA, 0x01, 0xF0, 0x02, 0x00, 0x59}), {});
  // Too short to hold cnt and a record.
  assert_records(frame_of({0xAA, 0x01, 0xF0, 0x01, 0x00}), {});
  // dataCount larger than the frame: the frame's own XOR is the bound.
  assert_records(frame_of({0xAA, 0x01, 0xF0, 0x20, 0x01, 0x09, 0x01, 0x01, 0x04, 0x00}), {{0x09, 1, 1, 0x04}});
}


using Bytes = std::vector<uint8_t>;

// Frames to `own` or broadcast that a framer of the flavor hands over from a capture stream; the stream is fed
// record by record at the record time, with the main-loop poll before each record.
template <std::size_t B, std::size_t R>
std::vector<Bytes> own_frames(Flavor flavor, uint8_t own, const uint8_t (&bytes)[B],
                              const capture::CaptureRecord (&recs)[R])
{
  Framer framer(flavor);
  framer.set_own_address(own);
  std::vector<Bytes> frames;
  Frame out;
  for (const capture::CaptureRecord &rec : recs)
  {
    framer.poll(rec.t_ms);
    for (uint8_t i = 0; i < rec.len; ++i)
    {
      if (framer.push(bytes[rec.offset + i], rec.t_ms, out) && (out.addr() == own || out.addr() == kBroadcast))
      {
        frames.emplace_back(out.bytes.begin(), out.bytes.begin() + out.len);
      }
    }
  }
  return frames;
}

// Checks that every frame is `want` and that there are n of them.
void assert_all(const std::vector<Bytes> &frames, std::size_t n, const Bytes &want)
{
  TEST_ASSERT_EQUAL_UINT32(n, frames.size());
  for (const Bytes &f : frames)
  {
    TEST_ASSERT_EQUAL_UINT32(want.size(), f.size());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want.data(), f.data(), want.size());
  }
}

// V30: steady polling (315 records): IO8 at 13 sees 8 STATUS, DFM at 23 8 STATUS, the SmartPanel at 5 7 STATUS,
// nothing else.
void test_v30_steady_polling()
{
  TEST_ASSERT_EQUAL_UINT32(315, sizeof(capture::kV30Records) / sizeof(capture::kV30Records[0]));
  assert_all(own_frames(Flavor::Io8, 0x0D, capture::kV30Bytes, capture::kV30Records), 8, {0xAA, 0x0D, 0x04, 0xA3});
  assert_all(own_frames(Flavor::Dfm, 0x17, capture::kV30Bytes, capture::kV30Records), 8, {0xAA, 0x17, 0x04, 0xB9});
  assert_all(own_frames(Flavor::SmartPanel, 0x05, capture::kV30Bytes, capture::kV30Records), 7,
             {0xAA, 0x05, 0x04, 0xAB});
}

// Model of the capture replay: an empty status reply, ACK to every record, the hub flag as set.
struct ReplayModule : Module
{
  bool hub_flag = false;

  // Empty record reply.
  bool on_status(bool, Frame &reply) noexcept override
  {
    RecordReply r;
    reply = r.finish();
    return true;
  }
  // Every record acknowledged.
  RecordResult on_record(const Record &) noexcept override { return RecordResult::Ack; }
  // No type-only reply.
  bool on_request(uint8_t, const uint8_t *, uint8_t, uint32_t, Frame &) noexcept override { return false; }
  // Nothing to mark.
  void on_forceask() noexcept override {}
  // DL events ignored.
  void on_dl_event(uint16_t, uint8_t) noexcept override {}
  // Hub flag.
  bool hub() const noexcept override { return hub_flag; }
  // Receive activity: no effect in the replay.
  void on_rx_activity() noexcept override {}
  // A contact never restarts the replayed module.
  bool on_contact(uint32_t) noexcept override { return false; }
};

// Collects the sent frames.
struct ReplaySink : ReplySink
{
  std::vector<Bytes> sent;

  // Stores a copy.
  void send(const Frame &frame) noexcept override
  {
    sent.emplace_back(frame.bytes.begin(), frame.bytes.begin() + frame.len);
  }
};

// Feeds the V31 stream to a link (poll before each record, reset on request); returns the replies.
std::vector<Bytes> replay_v31(Link &link, ReplaySink &sink)
{
  for (const capture::CaptureRecord &rec : capture::kV31Records)
  {
    link.poll(rec.t_ms);
    for (uint8_t i = 0; i < rec.len; ++i)
    {
      if (link.on_byte(capture::kV31Bytes[rec.offset + i], rec.t_ms).reset_request)
      {
        link.reset(rec.t_ms);
      }
    }
  }
  return sink.sent;
}

// V31: the CLU restart seen by the MINI (DFM, SN 537000145): RESET, FORCEASK, 24 broadcast SETLOCADDR, its own one
// to 23 answered with the hub record V10, then 3 STATUS, 2 1WIRE_DISC and 1 GET_VER to 23 (the window holds 3
// STATUS to 23: the byte stream has `AA 17 04 B9` three times).
void test_v31_restart_dfm()
{
  TEST_ASSERT_EQUAL_UINT32(790, sizeof(capture::kV31Records) / sizeof(capture::kV31Records[0]));
  const std::vector<Bytes> frames = own_frames(Flavor::Dfm, 0x17, capture::kV31Bytes, capture::kV31Records);
  std::map<Bytes, int> by_frame;
  int setlocaddr = 0;
  for (const Bytes &f : frames)
  {
    if (f[1] == kBroadcast && f[2] == kCodeSetLocAddr)
    {
      ++setlocaddr;
      continue;
    }
    ++by_frame[f];
  }
  TEST_ASSERT_EQUAL_INT(24, setlocaddr);
  TEST_ASSERT_EQUAL_UINT32(5, by_frame.size());
  TEST_ASSERT_EQUAL_INT(1, (by_frame[{0xAA, 0xFF, 0x07, 0x52}]));
  TEST_ASSERT_EQUAL_INT(1, (by_frame[{0xAA, 0xFF, 0x2A, 0x7F}]));
  TEST_ASSERT_EQUAL_INT(3, (by_frame[{0xAA, 0x17, 0x04, 0xB9}]));
  TEST_ASSERT_EQUAL_INT(2, (by_frame[{0xAA, 0x17, 0x0A, 0xB7}]));
  TEST_ASSERT_EQUAL_INT(1, (by_frame[{0xAA, 0x17, 0xF9, 0x44}]));
  ReplayModule model;
  model.hub_flag = true;
  ReplaySink sink;
  Link link(kSnMini, kIdentityMini, model, sink);
  const std::vector<Bytes> sent = replay_v31(link, sink);
  TEST_ASSERT_EQUAL_HEX8(0x17, link.address());
  // FORCEASK ACK, the hub record, 3 status replies, the GET_VER reply (1WIRE_DISC: no model reply here).
  TEST_ASSERT_EQUAL_UINT32(6, sent.size());
  const Bytes ack{0xAA, 0x00, 0x01, 0xAB};
  const Bytes hub{0xAA, 0x00, 0x0A, 0x01, 0x0C, 0x05, 0x00, 0xD1, 0xF8, 0x01, 0x20, 0x01, 0xA1};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(ack.data(), sent[0].data(), ack.size());
  TEST_ASSERT_EQUAL_HEX8_ARRAY(hub.data(), sent[1].data(), hub.size());
  const Bytes ver{0xAA, 0x00, 0x05, 0x01, 0x01, 0x0A, 0x02, 0xA7};
  TEST_ASSERT_EQUAL_INT(1, static_cast<int>(std::count(sent.begin(), sent.end(), ver)));
}

// V31 with the IO8 flavor and SN 330003784: address 9 and ACK to its SETLOCADDR (V3) after the FORCEASK ACK.
void test_v31_restart_io8()
{
  ReplayModule model;
  ReplaySink sink;
  Link link(kSnIo8, kIdentityIo8, model, sink);
  const std::vector<Bytes> sent = replay_v31(link, sink);
  TEST_ASSERT_EQUAL_HEX8(0x09, link.address());
  TEST_ASSERT_TRUE(sent.size() >= 2);
  const Bytes ack{0xAA, 0x00, 0x01, 0xAB};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(ack.data(), sent[0].data(), ack.size());
  TEST_ASSERT_EQUAL_HEX8_ARRAY(ack.data(), sent[1].data(), ack.size());
}

}  // namespace

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_tables_lengths);
  RUN_TEST(test_xor);
  RUN_TEST(test_ack_nack);
  RUN_TEST(test_records_io8_status);
  RUN_TEST(test_records_empty_and_refinish);
  RUN_TEST(test_records_limit);
  RUN_TEST(test_records_onewire_rules);
  RUN_TEST(test_records_output_analog_rules);
  RUN_TEST(test_records_full_frame_unchanged);
  RUN_TEST(test_hub_record);
  RUN_TEST(test_seek_reply);
  RUN_TEST(test_version);
  RUN_TEST(test_serial);
  RUN_TEST(test_data_replies);
  RUN_TEST(test_data_limit);
  RUN_TEST(test_dl_broadcast);
  RUN_TEST(test_frame_accessors);
  RUN_TEST(test_records_single);
  RUN_TEST(test_records_two);
  RUN_TEST(test_records_bounds);
  RUN_TEST(test_v30_steady_polling);
  RUN_TEST(test_v31_restart_dfm);
  RUN_TEST(test_v31_restart_io8);
  return UNITY_END();
}
