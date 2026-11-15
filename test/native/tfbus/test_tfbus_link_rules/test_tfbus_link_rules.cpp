// Native tests of the TF-Bus link rules of lib/tfbus/tfbus_link (Link) with a fake module and reply sink: every
// request rule per flavor (SETLOCADDR, RESET, SEEK, FORCEASK, PING, serial, 0x03, GET_VER, 0xFD, 0xF1, known codes
// without a handler, records, type-only requests), the CLU contact rules, the IO8 address loss and the SEEK reply.
// Capture vectors V1, V3-V11, V14, V15, V21, V22, V27 of the stage 1b task.
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_link_rules
#include <unity.h>

#include <initializer_list>
#include <vector>

#include "tfbus_link.h"
#include "tfbus_listen_module.h"
#include "tfbus_xor.h"

using namespace tfbus::link;

void setUp() {}
void tearDown() {}

namespace
{

using Bytes = std::vector<uint8_t>;

constexpr uint32_t kSnSmartPanel = 250006139;
constexpr uint32_t kSnIo8 = 330003784;
constexpr uint32_t kSnMini = 537000145;

const Bytes kAck{0xAA, 0x00, 0x01, 0xAB};
const Bytes kNack{0xAA, 0x00, 0x00, 0xAA};
const Bytes kStatusReply{0xAA, 0x00, 0x02, 0x00, 0xA8};

// Fake model: records every call, answers as configured.
struct FakeModule : Module
{
  bool status_reply = true;
  bool hub_flag = false;
  RecordResult record_result = RecordResult::Ack;
  bool request_reply = true;
  int status_calls = 0;
  bool last_force = false;
  std::vector<Record> records;
  std::vector<uint8_t> request_codes;
  uint8_t last_request_len = 0;
  int forceask_calls = 0;
  int dl_calls = 0;
  uint16_t dl_group = 0;
  uint8_t dl_event = 0;

  // STATUS: an empty record reply when configured.
  bool on_status(bool force, Frame &reply) noexcept override
  {
    ++status_calls;
    last_force = force;
    if (!status_reply)
    {
      return false;
    }
    reply = Frame{};
    reply.bytes = {0xAA, 0x00, 0x02, 0x00, 0xA8};
    reply.len = 5;
    return true;
  }
  // Records: stores the record, returns the configured result.
  RecordResult on_record(const Record &record) noexcept override
  {
    records.push_back(record);
    return record_result;
  }
  // Type-only request: replies ACK-like data `AA 00 02 code XOR` when configured.
  bool on_request(uint8_t code, const uint8_t *, uint8_t len, uint32_t, Frame &reply) noexcept override
  {
    request_codes.push_back(code);
    last_request_len = len;
    if (!request_reply)
    {
      return false;
    }
    reply = Frame{};
    reply.bytes = {0xAA, 0x00, 0x02, code, 0};
    reply.bytes[4] = xor_of(reply.bytes.data(), 4);
    reply.len = 5;
    return true;
  }
  // FORCEASK: counted.
  void on_forceask() noexcept override { ++forceask_calls; }
  // DL event: stored.
  void on_dl_event(uint16_t group, uint8_t event) noexcept override
  {
    ++dl_calls;
    dl_group = group;
    dl_event = event;
  }
  // Hub flag as configured.
  bool hub() const noexcept override { return hub_flag; }
  // Receive activity: no effect in these tests (test_tfbus_link_hooks counts it).
  void on_rx_activity() noexcept override {}
  // A contact never restarts the module in these tests (test_tfbus_link_hooks covers the restart).
  bool on_contact(uint32_t) noexcept override { return false; }
};

// Fake sink: collects the sent frames.
struct FakeSink : ReplySink
{
  std::vector<Bytes> sent;

  // Stores a copy of the frame.
  void send(const Frame &frame) noexcept override
  {
    sent.emplace_back(frame.bytes.begin(), frame.bytes.begin() + frame.len);
  }
};

// One link under test with its fakes.
struct Rig
{
  FakeModule model;
  FakeSink sink;
  Link link;

  // Link of the identity's flavor with the serial.
  Rig(uint32_t sn, const Identity &id) : link(sn, id, model, sink) {}

  // Feeds the bytes at time t; returns the outcome of the last completed frame.
  Outcome feed(const Bytes &bytes, uint32_t t = 0)
  {
    Outcome last;
    for (const uint8_t b : bytes)
    {
      const Outcome o = link.on_byte(b, t);
      if (o.frame)
      {
        last = o;
      }
    }
    return last;
  }
};

// Appends the XOR to the bytes.
Bytes with_xor(Bytes b)
{
  b.push_back(xor_of(b.data(), b.size()));
  return b;
}

// SETLOCADDR frame for the serial and address.
Bytes setlocaddr(uint32_t sn, uint8_t addr)
{
  return with_xor({0xAA, 0xFF, 0x02, static_cast<uint8_t>(sn), static_cast<uint8_t>(sn >> 8),
                   static_cast<uint8_t>(sn >> 16), static_cast<uint8_t>(sn >> 24), addr});
}

// Checks the list of sent frames.
void assert_sent(const FakeSink &sink, std::initializer_list<Bytes> want)
{
  TEST_ASSERT_EQUAL_UINT32(want.size(), sink.sent.size());
  std::size_t i = 0;
  for (const Bytes &w : want)
  {
    TEST_ASSERT_EQUAL_UINT32(w.size(), sink.sent[i].size());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(w.data(), sink.sent[i].data(), w.size());
    ++i;
  }
}

const Bytes kV1{0xAA, 0x0B, 0x04, 0xA5};
const Bytes kV4{0xAA, 0xFF, 0x07, 0x52};
const Bytes kV5{0xAA, 0xFF, 0x2A, 0x7F};
const Bytes kV6{0xAA, 0xFF, 0x08, 0x5D};
const Bytes kV7{0xAA, 0xFF, 0x02, 0x7B, 0xCA, 0xE6, 0x0E, 0x05, 0x0B};
const Bytes kV8{0xAA, 0xFF, 0x02, 0x48, 0x75, 0xAB, 0x13, 0x09, 0xDB};
const Bytes kV9{0xAA, 0xFF, 0x02, 0xD1, 0xF8, 0x01, 0x20, 0x17, 0x48};
const Bytes kV10{0xAA, 0x00, 0x0A, 0x01, 0x0C, 0x05, 0x00, 0xD1, 0xF8, 0x01, 0x20, 0x01, 0xA1};

// After construction and reset the address is 0xFF and there was no contact.
void test_initial_state()
{
  Rig r(kSnIo8, kIdentityIo8);
  TEST_ASSERT_EQUAL_HEX8(0xFF, r.link.address());
  TEST_ASSERT_EQUAL_UINT32(kNoContact, r.link.ms_since_contact(5));
}

// V8: IO8 SETLOCADDR with its SN -> ACK, address 9, contact; other SN silent; address 0 or FF -> NACK, unchanged.
void test_io8_setlocaddr()
{
  Rig r(kSnIo8, kIdentityIo8);
  const Outcome o = r.feed(kV8, 100);
  assert_sent(r.sink, {kAck});
  TEST_ASSERT_EQUAL_HEX8(0x09, r.link.address());
  TEST_ASSERT_TRUE(o.dispatched);
  TEST_ASSERT_EQUAL_UINT32(5, r.link.ms_since_contact(105));
  r.sink.sent.clear();
  r.feed(kV7);
  r.feed(kV9);
  TEST_ASSERT_EQUAL_UINT32(0, r.sink.sent.size());
  r.feed(setlocaddr(kSnIo8, 0x00));
  r.feed(setlocaddr(kSnIo8, 0xFF));
  assert_sent(r.sink, {kNack, kNack});
  TEST_ASSERT_EQUAL_HEX8(0x09, r.link.address());
}

// V9/V10: DFM SETLOCADDR -> address 23 and the hub record; without the hub flag ACK; 0/FF NACK; other SN silent.
void test_dfm_setlocaddr()
{
  Rig r(kSnMini, kIdentityMini);
  r.model.hub_flag = true;
  r.feed(kV9);
  assert_sent(r.sink, {kV10});
  TEST_ASSERT_EQUAL_HEX8(0x17, r.link.address());
  Rig n(kSnMini, kIdentityMini);
  n.feed(kV9);
  n.feed(setlocaddr(kSnMini, 0x00));
  n.feed(setlocaddr(kSnMini, 0xFF));
  n.feed(kV8);
  assert_sent(n.sink, {kAck, kNack, kNack});
  TEST_ASSERT_EQUAL_HEX8(0x17, n.link.address());
}

// V7: SmartPanel SETLOCADDR -> ACK, address 5; address 0 or FF -> ACK, address unchanged (never NACK); other SN
// silent.
void test_sp_setlocaddr()
{
  Rig r(kSnSmartPanel, kIdentitySmartPanel);
  r.feed(kV7, 10);
  assert_sent(r.sink, {kAck});
  TEST_ASSERT_EQUAL_HEX8(0x05, r.link.address());
  TEST_ASSERT_EQUAL_UINT32(0, r.link.ms_since_contact(10));
  r.feed(setlocaddr(kSnSmartPanel, 0x00));
  r.feed(setlocaddr(kSnSmartPanel, 0xFF));
  r.feed(kV8);
  assert_sent(r.sink, {kAck, kAck, kAck});
  TEST_ASSERT_EQUAL_HEX8(0x05, r.link.address());
}

// V4: RESET in every flavor: no reply, reset request; reset() puts the address back to 0xFF.
void test_reset()
{
  for (const Identity &id : {kIdentityIo8, kIdentityMini, kIdentitySmartPanel})
  {
    const uint32_t sn = id.flavor == Flavor::Io8 ? kSnIo8 : id.flavor == Flavor::Dfm ? kSnMini : kSnSmartPanel;
    Rig r(sn, id);
    r.feed(setlocaddr(sn, 0x0B));
    r.sink.sent.clear();
    const Outcome o = r.feed(kV4, 50);
    TEST_ASSERT_TRUE(o.reset_request);
    TEST_ASSERT_EQUAL_UINT32(0, r.sink.sent.size());
    r.link.reset(60);
    TEST_ASSERT_EQUAL_HEX8(0xFF, r.link.address());
    TEST_ASSERT_EQUAL_UINT32(kNoContact, r.link.ms_since_contact(70));
  }
}

// V5: FORCEASK: IO8 ACK only; DFM ACK after marking the model; SmartPanel nothing.
void test_forceask()
{
  Rig io8(kSnIo8, kIdentityIo8);
  io8.feed(kV5);
  assert_sent(io8.sink, {kAck});
  TEST_ASSERT_EQUAL_INT(0, io8.model.forceask_calls);
  Rig dfm(kSnMini, kIdentityMini);
  dfm.feed(kV5);
  assert_sent(dfm.sink, {kAck});
  TEST_ASSERT_EQUAL_INT(1, dfm.model.forceask_calls);
  Rig sp(kSnSmartPanel, kIdentitySmartPanel);
  const Outcome o = sp.feed(kV5);
  TEST_ASSERT_FALSE(o.frame);
  TEST_ASSERT_EQUAL_UINT32(0, sp.sink.sent.size());
}

// V6/V11: SEEK while unaddressed schedules the reply; poll sends it when due (IO8: > delay + 1 ms).  Addressed:
// no timer.  The module code does not check the address again at send time: a SETLOCADDR in between does not stop
// the reply.
void test_seek_reply()
{
  Rig r(kSnIo8, kIdentityIo8);
  const Outcome o = r.feed(kV6, 0);
  TEST_ASSERT_TRUE(o.seek_scheduled);
  TEST_ASSERT_EQUAL_UINT32(0, r.link.ms_since_contact(0));
  // Index 1, tick 0: ((0 + 0x48) mod 80) + (0x75 mod 20) = 89 -> 890 ms.
  TEST_ASSERT_FALSE(r.link.poll(891));
  TEST_ASSERT_TRUE(r.link.poll(892));
  assert_sent(r.sink, {{0xAA, 0x00, 0x08, 0x48, 0x75, 0xAB, 0x13, 0x1E, 0x02, 0x02, 0x39}});
  TEST_ASSERT_FALSE(r.link.poll(2000));
  // Scheduled, then addressed before it is due: still sent.
  r.sink.sent.clear();
  r.feed(kV6, 3000);
  r.feed(kV8, 3001);
  TEST_ASSERT_EQUAL_HEX8(0x09, r.link.address());
  TEST_ASSERT_TRUE(r.link.poll(4000));
  TEST_ASSERT_EQUAL_UINT32(2, r.sink.sent.size());
  // Addressed SEEK: no timer.
  const Outcome a = r.feed(kV6, 5000);
  TEST_ASSERT_FALSE(a.seek_scheduled);
  TEST_ASSERT_FALSE(r.link.poll(6000));
}

// DFM and SmartPanel SEEK replies (production identities with the image values) are scheduled and sent.
void test_seek_reply_dfm_sp()
{
  Rig d(kSnMini, kIdentityMini);
  d.feed(kV6, 0);
  TEST_ASSERT_FALSE(d.link.poll(56));
  TEST_ASSERT_TRUE(d.link.poll(57));
  assert_sent(d.sink, {{0xAA, 0x00, 0x08, 0xD1, 0xF8, 0x01, 0x20, 0x37, 0x02, 0x01, 0x9E}});
  Rig s(kSnSmartPanel, kIdentitySmartPanel);
  const Outcome o = s.feed(kV6, 0);
  TEST_ASSERT_TRUE(o.seek_scheduled);
  TEST_ASSERT_TRUE(s.link.poll(1000));
  assert_sent(s.sink, {{0xAA, 0x00, 0x08, 0x7B, 0xCA, 0xE6, 0x0E, 0x03, 0x03, 0x07, 0xFC}});
}

// PING, serial and GET_VER (V14) in every flavor.
void test_ping_serial_version()
{
  for (const Identity &id : {kIdentityIo8, kIdentityMini, kIdentitySmartPanel})
  {
    const uint32_t sn = id.flavor == Flavor::Io8 ? kSnIo8 : id.flavor == Flavor::Dfm ? kSnMini : kSnSmartPanel;
    Rig r(sn, id);
    r.feed(setlocaddr(sn, 0x17));
    r.sink.sent.clear();
    r.feed(with_xor({0xAA, 0x17, 0x01}));
    r.feed(with_xor({0xAA, 0x17, 0x05}));
    r.feed({0xAA, 0x17, 0xF9, 0x44});
    TEST_ASSERT_EQUAL_UINT32(3, r.sink.sent.size());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kAck.data(), r.sink.sent[0].data(), 4);
    TEST_ASSERT_EQUAL_HEX8(static_cast<uint8_t>(sn), r.sink.sent[1][3]);
    TEST_ASSERT_EQUAL_HEX8(id.ver[0], r.sink.sent[2][3]);
  }
}

// V1: STATUS to 11 is answered at address 11 and ignored at another address (every flavor); FORCE_GET_STATUS passes
// force; IO8 takes contact with the reply, not without one.
void test_status_address_filter()
{
  for (const Identity &id : {kIdentityIo8, kIdentityMini, kIdentitySmartPanel})
  {
    const uint32_t sn = id.flavor == Flavor::Io8 ? kSnIo8 : id.flavor == Flavor::Dfm ? kSnMini : kSnSmartPanel;
    Rig r(sn, id);
    r.feed(setlocaddr(sn, 0x0B));
    r.sink.sent.clear();
    r.feed(kV1);
    assert_sent(r.sink, {kStatusReply});
    TEST_ASSERT_FALSE(r.model.last_force);
    Rig o(sn, id);
    o.feed(setlocaddr(sn, 0x0C));
    o.sink.sent.clear();
    o.feed(kV1);
    TEST_ASSERT_EQUAL_UINT32(0, o.sink.sent.size());
    TEST_ASSERT_EQUAL_INT(0, o.model.status_calls);
  }
  Rig f(kSnIo8, kIdentityIo8);
  f.feed(with_xor({0xAA, 0xFF, 0x0B}), 7);
  TEST_ASSERT_TRUE(f.model.last_force);
  TEST_ASSERT_EQUAL_UINT32(0, f.link.ms_since_contact(7));
  Rig n(kSnIo8, kIdentityIo8);
  n.model.status_reply = false;
  n.feed(with_xor({0xAA, 0xFF, 0x04}));
  TEST_ASSERT_EQUAL_UINT32(0, n.sink.sent.size());
  TEST_ASSERT_EQUAL_UINT32(kNoContact, n.link.ms_since_contact(1));
}

// 0x03: IO8 reads the 4 bytes after the code with table length 0 (XOR and cleared bytes): no reply for a real SN;
// the DFM does not frame it; the SmartPanel (n = 8) answers its own SN with the serial reply, other SNs not.
void test_check_serial()
{
  Rig io8(kSnIo8, kIdentityIo8);
  const Outcome o = io8.feed(with_xor({0xAA, 0xFF, 0x03}));
  TEST_ASSERT_TRUE(o.dispatched);
  TEST_ASSERT_EQUAL_UINT32(0, io8.sink.sent.size());
  // A serial whose bytes equal the XOR and three zeros matches (the module reads the same bytes).
  Rig odd(0x00000056, kIdentityIo8);
  odd.feed({0xAA, 0xFF, 0x03, 0x56});
  TEST_ASSERT_EQUAL_UINT32(1, odd.sink.sent.size());
  Rig dfm(kSnMini, kIdentityMini);
  TEST_ASSERT_FALSE(dfm.feed(with_xor({0xAA, 0xFF, 0x03})).frame);
  Rig sp(kSnSmartPanel, kIdentitySmartPanel);
  sp.feed(with_xor({0xAA, 0xFF, 0x03, 0x7B, 0xCA, 0xE6, 0x0E, 1, 2, 3, 4}));
  sp.feed(with_xor({0xAA, 0xFF, 0x03, 0x7B, 0xCA, 0xE6, 0x0F, 1, 2, 3, 4}));
  assert_sent(sp.sink, {{0xAA, 0x00, 0x05, 0x7B, 0xCA, 0xE6, 0x0E, 0xF6}});
}

// 0xFD: silent in IO8 (dispatched: it has a handler) and DFM; 0x19: IO8 ACK.
void test_fd_and_0x19()
{
  Rig io8(kSnIo8, kIdentityIo8);
  const Outcome o = io8.feed(with_xor({0xAA, 0xFF, 0xFD, 1, 2, 3}));
  TEST_ASSERT_TRUE(o.dispatched);
  io8.feed(with_xor({0xAA, 0xFF, 0x19}));
  assert_sent(io8.sink, {kAck});
  Rig dfm(kSnMini, kIdentityMini);
  const Outcome d = dfm.feed(with_xor({0xAA, 0xFF, 0xFD, 1, 2, 3}));
  TEST_ASSERT_TRUE(d.frame);
  TEST_ASSERT_FALSE(d.dispatched);
  TEST_ASSERT_EQUAL_UINT32(0, dfm.sink.sent.size());
}

// 0xF1: IO8 hands the DL event to the model; DFM frames and ignores it and takes no contact.
void test_dl_event()
{
  const Bytes f1 = with_xor({0xAA, 0xFF, 0xF1, 0x01, 0x02, 0x05});
  Rig io8(kSnIo8, kIdentityIo8);
  io8.feed(f1);
  TEST_ASSERT_EQUAL_INT(1, io8.model.dl_calls);
  TEST_ASSERT_EQUAL_HEX16(0x0201, io8.model.dl_group);
  TEST_ASSERT_EQUAL_HEX8(0x05, io8.model.dl_event);
  TEST_ASSERT_EQUAL_UINT32(0, io8.sink.sent.size());
  Rig dfm(kSnMini, kIdentityMini);
  const Outcome o = dfm.feed(f1);
  TEST_ASSERT_TRUE(o.frame);
  TEST_ASSERT_EQUAL_INT(0, dfm.model.dl_calls);
  TEST_ASSERT_EQUAL_UINT32(kNoContact, dfm.link.ms_since_contact(1));
}

// Known-list codes without a handler: framed, no reply, not dispatched (IO8 0x30, DFM 0x06).
void test_known_without_handler()
{
  Bytes v30{0xAA, 0xFF, 0x30};
  v30.insert(v30.end(), 22, 0x00);
  Rig io8(kSnIo8, kIdentityIo8);
  const Outcome o = io8.feed(with_xor(v30));
  TEST_ASSERT_TRUE(o.frame);
  TEST_ASSERT_FALSE(o.dispatched);
  TEST_ASSERT_EQUAL_UINT32(0, io8.sink.sent.size());
  Rig dfm(kSnMini, kIdentityMini);
  const Outcome d = dfm.feed(with_xor({0xAA, 0xFF, 0x06}));
  TEST_ASSERT_TRUE(d.frame);
  TEST_ASSERT_FALSE(d.dispatched);
  TEST_ASSERT_EQUAL_UINT32(0, dfm.sink.sent.size());
  TEST_ASSERT_EQUAL_UINT32(0, dfm.model.request_codes.size());
}

// V15/V21: one reply per record (IO8 0xF0; DFM 0xF0 and 0x10); NACK, no-reply and unknown records.
void test_records_per_record_reply()
{
  const Bytes v15{0xAA, 0x0D, 0xF0, 0x06, 0x01, 0x09, 0x01, 0x01, 0x01, 0x58};
  const Bytes v21{0xAA, 0x01, 0xF0, 0x0A, 0x02, 0x09, 0x01, 0x01, 0x04, 0x08, 0x01, 0x01, 0x08, 0x5E};
  Rig r(kSnIo8, kIdentityIo8);
  r.feed(setlocaddr(kSnIo8, 0x0D));
  r.sink.sent.clear();
  const Outcome o = r.feed(v15);
  TEST_ASSERT_TRUE(o.dispatched);
  assert_sent(r.sink, {kAck});
  TEST_ASSERT_EQUAL_UINT32(1, r.model.records.size());
  TEST_ASSERT_EQUAL_HEX8(0x09, r.model.records[0].type);
  Rig two(kSnIo8, kIdentityIo8);
  two.feed(setlocaddr(kSnIo8, 0x01));
  two.sink.sent.clear();
  two.feed(v21);
  assert_sent(two.sink, {kAck, kAck});
  two.sink.sent.clear();
  two.model.record_result = RecordResult::Nack;
  two.feed(v21);
  assert_sent(two.sink, {kNack, kNack});
  two.sink.sent.clear();
  two.model.record_result = RecordResult::Handled;
  TEST_ASSERT_TRUE(two.feed(v21).dispatched);
  TEST_ASSERT_EQUAL_UINT32(0, two.sink.sent.size());
  two.model.record_result = RecordResult::Unknown;
  TEST_ASSERT_FALSE(two.feed(v21).dispatched);
  TEST_ASSERT_EQUAL_UINT32(0, two.sink.sent.size());
  Rig dfm(kSnMini, kIdentityMini);
  dfm.feed(with_xor({0xAA, 0xFF, 0x10, 0x06, 0x01, 0x09, 0x01, 0x01, 0x01}));
  dfm.feed(with_xor({0xAA, 0xFF, 0xF0, 0x06, 0x01, 0x09, 0x01, 0x01, 0x01}));
  assert_sent(dfm.sink, {kAck, kAck});
}

// V22, V27: type-only requests go to the model (SmartPanel 0x30 with 22 payload bytes, 0x11; DFM 0x0A); no reply
// when the model has none.
void test_model_requests()
{
  Rig sp(kSnSmartPanel, kIdentitySmartPanel);
  sp.feed(kV7);
  sp.sink.sent.clear();
  Bytes v22{0xAA, 0x05, 0x30, 0x09, 0x0A};
  v22.insert(v22.end(), 20, 0x00);
  v22.push_back(0x9C);
  sp.feed(v22);
  sp.feed(with_xor({0xAA, 0x05, 0x11, 0x01}));
  TEST_ASSERT_EQUAL_UINT32(2, sp.model.request_codes.size());
  TEST_ASSERT_EQUAL_HEX8(0x30, sp.model.request_codes[0]);
  TEST_ASSERT_EQUAL_UINT8(1, sp.model.last_request_len);
  TEST_ASSERT_EQUAL_UINT32(2, sp.sink.sent.size());
  sp.model.request_reply = false;
  sp.feed(with_xor({0xAA, 0x05, 0x12, 0x01}));
  TEST_ASSERT_EQUAL_UINT32(2, sp.sink.sent.size());
  // 0x06: no action, no reply; STATUS through the model.
  sp.feed(with_xor({0xAA, 0x05, 0x06}));
  sp.feed(with_xor({0xAA, 0x05, 0x04}));
  TEST_ASSERT_EQUAL_UINT32(3, sp.sink.sent.size());
  Rig dfm(kSnMini, kIdentityMini);
  dfm.feed(kV9);
  dfm.sink.sent.clear();
  dfm.feed({0xAA, 0x17, 0x0A, 0xB7});
  TEST_ASSERT_EQUAL_UINT32(1, dfm.model.request_codes.size());
  TEST_ASSERT_EQUAL_HEX8(0x0A, dfm.model.request_codes[0]);
  TEST_ASSERT_EQUAL_UINT32(1, dfm.sink.sent.size());
}

// Contact rules: IO8 PING is no contact; DFM any frame to any address (but 0xF1); SmartPanel PING, own SETLOCADDR,
// STATUS and SEEK, not the serial request.
void test_contact_rules()
{
  Rig io8(kSnIo8, kIdentityIo8);
  io8.feed(with_xor({0xAA, 0xFF, 0x01}), 5);
  TEST_ASSERT_EQUAL_UINT32(kNoContact, io8.link.ms_since_contact(5));
  Rig dfm(kSnMini, kIdentityMini);
  dfm.feed(kV1, 40);
  TEST_ASSERT_EQUAL_UINT32(2, dfm.link.ms_since_contact(42));
  TEST_ASSERT_EQUAL_UINT32(0, dfm.sink.sent.size());
  Rig sp(kSnSmartPanel, kIdentitySmartPanel);
  sp.feed(with_xor({0xAA, 0xFF, 0x05}), 3);
  TEST_ASSERT_EQUAL_UINT32(kNoContact, sp.link.ms_since_contact(3));
  sp.feed(with_xor({0xAA, 0xFF, 0x01}), 4);
  TEST_ASSERT_EQUAL_UINT32(0, sp.link.ms_since_contact(4));
  sp.feed(with_xor({0xAA, 0xFF, 0x04}), 8);
  TEST_ASSERT_EQUAL_UINT32(0, sp.link.ms_since_contact(8));
  sp.feed(kV6, 9);
  TEST_ASSERT_EQUAL_UINT32(1, sp.link.ms_since_contact(10));
}

// IO8 address loss: 10 000 ms after the last dispatched frame the address stays, 10 001 ms it is lost and the
// buffer cleared; foreign and handler-less frames do not restart the time.  DFM and SmartPanel never lose it.
void test_address_loss()
{
  Rig r(kSnIo8, kIdentityIo8);
  r.feed(kV8, 1000);
  r.feed(kV1, 5000);  // foreign address: not dispatched
  Bytes v30{0xAA, 0x09, 0x30};
  v30.insert(v30.end(), 22, 0x00);
  r.feed(with_xor(v30), 6000);  // known list only: not dispatched
  r.feed({0xAA, 0x09}, 10990);  // partial frame in the buffer
  r.link.poll(11000);
  TEST_ASSERT_EQUAL_HEX8(0x09, r.link.address());
  r.link.poll(11001);
  TEST_ASSERT_EQUAL_HEX8(0xFF, r.link.address());
  // The buffer was cleared: the rest of the partial frame gives nothing.
  TEST_ASSERT_FALSE(r.feed({0x04, 0xA7}, 11002).frame);
  // A dispatched frame restarts the time.
  r.feed(kV8, 20000);
  r.feed(with_xor({0xAA, 0x09, 0x01}), 25000);
  r.link.poll(35000);
  TEST_ASSERT_EQUAL_HEX8(0x09, r.link.address());
  r.link.poll(35001);
  TEST_ASSERT_EQUAL_HEX8(0xFF, r.link.address());
  Rig d(kSnMini, kIdentityMini);
  d.feed(kV9, 0);
  d.link.poll(1000000);
  TEST_ASSERT_EQUAL_HEX8(0x17, d.link.address());
  Rig s(kSnSmartPanel, kIdentitySmartPanel);
  s.feed(kV7, 0);
  s.link.poll(1000000);
  TEST_ASSERT_EQUAL_HEX8(0x05, s.link.address());
}

// SmartPanel receive reset through the link poll: a partial frame older than 1000 ms is dropped.
void test_sp_poll_resets_buffer()
{
  Rig s(kSnSmartPanel, kIdentitySmartPanel);
  s.feed({0xAA, 0xFF}, 500);
  s.link.poll(1001);
  TEST_ASSERT_FALSE(s.feed({0x01, 0x54}, 1002).frame);
  TEST_ASSERT_TRUE(s.feed({0xAA, 0xFF, 0x01, 0x54}, 1003).frame);
}

// The link reports the framer's XOR error count; reset() keeps it.
void test_link_xor_errors()
{
  Rig r(1, kIdentityIo8);
  r.feed({0xAA, 0x0B, 0x04, 0xA4});
  TEST_ASSERT_EQUAL_UINT32(1, r.link.xor_errors());
  r.link.reset(0);
  TEST_ASSERT_EQUAL_UINT32(1, r.link.xor_errors());
}

// ms_to_next_poll, IO8: the address loss at an elapsed 10001 ms after the last dispatched frame.
void test_next_poll_io8_loss()
{
  Rig r(kSnIo8, kIdentityIo8);
  TEST_ASSERT_EQUAL_UINT32(10001, r.link.ms_to_next_poll(0));
  r.feed(kV8, 1000);
  TEST_ASSERT_EQUAL_UINT32(10001, r.link.ms_to_next_poll(1000));
  TEST_ASSERT_EQUAL_UINT32(1, r.link.ms_to_next_poll(11000));
  TEST_ASSERT_EQUAL_UINT32(0, r.link.ms_to_next_poll(11001));
  TEST_ASSERT_EQUAL_UINT32(0, r.link.ms_to_next_poll(20000));
}

// ms_to_next_poll, DFM: nothing to do (never) until a SEEK; then its delay (57 ms for the capture MINI), 0 when due,
// never again after the reply.
void test_next_poll_dfm_seek()
{
  Rig r(kSnMini, kIdentityMini);
  TEST_ASSERT_EQUAL_UINT32(kSeekNever, r.link.ms_to_next_poll(0));
  TEST_ASSERT_TRUE(r.feed(with_xor({0xAA, 0xFF, 0x08}), 100).seek_scheduled);
  TEST_ASSERT_EQUAL_UINT32(57, r.link.ms_to_next_poll(100));
  TEST_ASSERT_EQUAL_UINT32(1, r.link.ms_to_next_poll(156));
  TEST_ASSERT_FALSE(r.link.poll(156));
  TEST_ASSERT_EQUAL_UINT32(0, r.link.ms_to_next_poll(157));
  TEST_ASSERT_TRUE(r.link.poll(157));
  TEST_ASSERT_EQUAL_UINT32(kSeekNever, r.link.ms_to_next_poll(158));
}

// ms_to_next_poll, SmartPanel: the receive reset at an elapsed 1001 ms; a SEEK sooner than that wins; IO8: the
// SEEK (delay + 2) before the address loss.
void test_next_poll_sp_and_io8_seek()
{
  Rig sp(kSnSmartPanel, kIdentitySmartPanel);
  TEST_ASSERT_EQUAL_UINT32(1001, sp.link.ms_to_next_poll(0));
  TEST_ASSERT_EQUAL_UINT32(501, sp.link.ms_to_next_poll(500));
  TEST_ASSERT_EQUAL_UINT32(0, sp.link.ms_to_next_poll(1001));
  Rig io(kSnIo8, kIdentityIo8);
  io.feed(with_xor({0xAA, 0xFF, 0x08}), 2000);
  SeekTimer t;
  t.on_seek(Flavor::Io8, kSnIo8, 2000, true);
  TEST_ASSERT_EQUAL_UINT32(t.delay_ms() + 2, io.link.ms_to_next_poll(2000));
  TEST_ASSERT_EQUAL_UINT32(t.delay_ms() + 2, t.ms_until_due(2000));
  TEST_ASSERT_FALSE(t.expired(2000 + t.delay_ms() + 1));
  TEST_ASSERT_EQUAL_UINT32(1, t.ms_until_due(2000 + t.delay_ms() + 1));
  TEST_ASSERT_EQUAL_UINT32(0, t.ms_until_due(2000 + t.delay_ms() + 2));
  TEST_ASSERT_TRUE(t.expired(2000 + t.delay_ms() + 2));
  Framer f(Flavor::Dfm);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, f.ms_until_reset(5));
}

// The listen-only model: the link's own rules still produce their frames (here the SETLOCADDR ACK), the model adds
// none: no STATUS reply, records unknown, no type-only reply, no hub.
void test_listen_module()
{
  ListenModule model;
  FakeSink sink;
  Link link(kSnIo8, kIdentityIo8, model, sink);
  for (const uint8_t b : kV8)
  {
    link.on_byte(b, 0);
  }
  TEST_ASSERT_EQUAL_UINT32(1, sink.sent.size());
  for (const uint8_t b : with_xor({0xAA, 0x09, 0x04}))
  {
    link.on_byte(b, 10);
  }
  for (const uint8_t b : Bytes{0xAA, 0x09, 0xF0, 0x06, 0x01, 0x09, 0x01, 0x01, 0x01, 0x5C})
  {
    link.on_byte(b, 20);
  }
  TEST_ASSERT_EQUAL_UINT32(1, sink.sent.size());
  TEST_ASSERT_EQUAL_UINT32(0, link.xor_errors());
  Frame reply;
  const uint8_t payload[1] = {0};
  TEST_ASSERT_FALSE(model.on_status(true, reply));
  TEST_ASSERT_FALSE(model.on_request(0x11, payload, 1, 0, reply));
  TEST_ASSERT_EQUAL(RecordResult::Unknown, model.on_record(Record{}));
  model.on_forceask();
  model.on_dl_event(1, 2);
  TEST_ASSERT_FALSE(model.hub());
}

// Sink that records the address of the link's last frame while each reply is sent.
struct AddrSink : ReplySink
{
  const Link *link = nullptr;
  std::vector<uint8_t> addrs;

  // Stores the address of the frame being handled.
  void send(const Frame &) noexcept override { addrs.push_back(link->last_frame().addr()); }
};

// last_frame(): empty at first, the complete frame afterwards (also inside the reply), unchanged by a partial frame
// and by reset().
void test_last_frame()
{
  ListenModule model;
  AddrSink sink;
  Link link(kSnIo8, kIdentityIo8, model, sink);
  sink.link = &link;
  TEST_ASSERT_EQUAL_UINT8(0, link.last_frame().len);
  for (const uint8_t b : kV8)
  {
    link.on_byte(b, 0);
  }
  TEST_ASSERT_EQUAL_UINT8(kV8.size(), link.last_frame().len);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(kV8.data(), link.last_frame().bytes.data(), kV8.size());
  TEST_ASSERT_EQUAL_UINT32(1, sink.addrs.size());
  TEST_ASSERT_EQUAL_HEX8(0xFF, sink.addrs[0]);
  link.on_byte(0xAA, 5);
  link.on_byte(0x09, 5);
  link.reset(6);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(kV8.data(), link.last_frame().bytes.data(), kV8.size());
}

}  // namespace

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_initial_state);
  RUN_TEST(test_io8_setlocaddr);
  RUN_TEST(test_dfm_setlocaddr);
  RUN_TEST(test_sp_setlocaddr);
  RUN_TEST(test_reset);
  RUN_TEST(test_forceask);
  RUN_TEST(test_seek_reply);
  RUN_TEST(test_seek_reply_dfm_sp);
  RUN_TEST(test_ping_serial_version);
  RUN_TEST(test_status_address_filter);
  RUN_TEST(test_check_serial);
  RUN_TEST(test_fd_and_0x19);
  RUN_TEST(test_dl_event);
  RUN_TEST(test_known_without_handler);
  RUN_TEST(test_records_per_record_reply);
  RUN_TEST(test_model_requests);
  RUN_TEST(test_contact_rules);
  RUN_TEST(test_address_loss);
  RUN_TEST(test_sp_poll_resets_buffer);
  RUN_TEST(test_link_xor_errors);
  RUN_TEST(test_next_poll_io8_loss);
  RUN_TEST(test_next_poll_dfm_seek);
  RUN_TEST(test_next_poll_sp_and_io8_seek);
  RUN_TEST(test_listen_module);
  RUN_TEST(test_last_frame);
  return UNITY_END();
}
