// Native tests of the two model hooks of lib/tfbus/tfbus_link (stage 1d): Module::on_rx_activity() (SmartPanel
// `tfb_rx_byte` 0x64d8 calls `prox_invalidate` 0xa21c on every byte from the 4th of a frame whose byte 0 is AA and
// byte 1 the own address or FF, before the code lookup and the XOR check) and Module::on_contact() (SP
// `link_on_clu_frame` 0x89e4 / `link_set_state` 0x8990: the CLU's return after NO CLU restarts the module inside the
// request handler), with a counting fake model and a collecting reply sink.
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_link_hooks
#include <unity.h>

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

// Fake model: counts the hook calls, restarts on contact while `restart` is set, answers STATUS with ACK.
struct HookModule : Module
{
  int activity = 0;
  int contacts = 0;
  uint32_t contact_ms = 0;
  bool restart = false;
  int status_calls = 0;
  bool forced_status = false;

  // STATUS: ACK reply; a forced call is remembered.
  bool on_status(bool force, Frame &reply) noexcept override
  {
    ++status_calls;
    forced_status = forced_status || force;
    reply = Frame{};
    reply.bytes = {0xAA, 0x00, 0x01, 0xAB};
    reply.len = 4;
    return true;
  }
  // Records are not used here.
  RecordResult on_record(const Record &) noexcept override { return RecordResult::Unknown; }
  // No type-only reply.
  bool on_request(uint8_t, const uint8_t *, uint8_t, uint32_t, Frame &) noexcept override { return false; }
  // FORCEASK has no effect.
  void on_forceask() noexcept override {}
  // DL events have no effect.
  void on_dl_event(uint16_t, uint8_t) noexcept override {}
  // Not a hub.
  bool hub() const noexcept override { return false; }
  // Counts the receive activity.
  void on_rx_activity() noexcept override { ++activity; }
  // Counts the contact and returns the configured restart.
  bool on_contact(uint32_t now_ms) noexcept override
  {
    ++contacts;
    contact_ms = now_ms;
    return restart;
  }
};

// Fake sink: collects the sent frames.
struct Sink : ReplySink
{
  std::vector<Bytes> sent;

  // Stores a copy of the frame.
  void send(const Frame &frame) noexcept override
  {
    sent.emplace_back(frame.bytes.begin(), frame.bytes.begin() + frame.len);
  }
};

// One link with its fakes.
struct Rig
{
  HookModule model;
  Sink sink;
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

// SmartPanel at address 5 with the counters cleared.
void address_panel(Rig &r)
{
  r.feed(setlocaddr(kSnSmartPanel, 0x05));
  TEST_ASSERT_EQUAL_HEX8(0x05, r.link.address());
  r.model.activity = 0;
  r.model.contacts = 0;
  r.sink.sent.clear();
}

// A 3-byte own frame start calls nothing; the 4th byte (the XOR of a STATUS) calls once.
void test_activity_from_fourth_byte()
{
  Rig r(kSnSmartPanel, kIdentitySmartPanel);
  address_panel(r);
  r.feed({0xAA, 0x05, 0x04});
  TEST_ASSERT_EQUAL_INT(0, r.model.activity);
  r.feed({0xAB});
  TEST_ASSERT_EQUAL_INT(1, r.model.activity);
  TEST_ASSERT_EQUAL_INT(1, r.model.status_calls);
}

// A frame to another address calls nothing; broadcast frames call like own ones.
void test_activity_foreign_and_broadcast()
{
  Rig r(kSnSmartPanel, kIdentitySmartPanel);
  address_panel(r);
  r.feed(with_xor({0xAA, 0x07, 0x04}));
  TEST_ASSERT_EQUAL_INT(0, r.model.activity);
  r.feed(with_xor({0xAA, 0xFF, 0x2A}));
  TEST_ASSERT_EQUAL_INT(1, r.model.activity);
}

// A bad XOR and an unknown code still give the call of their 4th byte (before the lookup and the XOR check).
void test_activity_bad_xor_unknown_code()
{
  Rig r(kSnSmartPanel, kIdentitySmartPanel);
  address_panel(r);
  r.feed({0xAA, 0x05, 0x04, 0x00});
  TEST_ASSERT_EQUAL_INT(1, r.model.activity);
  TEST_ASSERT_EQUAL_INT(0, r.model.status_calls);
  r.feed({0xAA, 0x05, 0x99, 0x00});
  TEST_ASSERT_EQUAL_INT(2, r.model.activity);
}

// A 26-byte 0x30 frame calls on every byte from the 4th: 23 calls.
void test_activity_long_frame()
{
  Rig r(kSnSmartPanel, kIdentitySmartPanel);
  address_panel(r);
  Bytes f{0xAA, 0x05, 0x30};
  f.resize(25, 0x00);
  r.feed(with_xor(f));
  TEST_ASSERT_EQUAL_INT(23, r.model.activity);
}

// The IO8 and DFM flavors never call it.
void test_activity_not_for_io8_dfm()
{
  Rig io8(kSnIo8, kIdentityIo8);
  io8.feed(with_xor({0xAA, 0xFF, 0x30, 0x00, 0x00, 0x00, 0x00}));
  io8.feed(with_xor({0xAA, 0xFF, 0x04}));
  TEST_ASSERT_EQUAL_INT(0, io8.model.activity);
  Rig dfm(kSnMini, kIdentityMini);
  dfm.feed(with_xor({0xAA, 0xFF, 0x04}));
  TEST_ASSERT_EQUAL_INT(0, dfm.model.activity);
}

// Contact without a restart: PING ACK, the contact time goes to the model.
void test_contact_without_restart()
{
  Rig r(kSnSmartPanel, kIdentitySmartPanel);
  address_panel(r);
  const Outcome o = r.feed(with_xor({0xAA, 0x05, 0x01}), 1234);
  TEST_ASSERT_FALSE(o.reset_request);
  TEST_ASSERT_EQUAL_INT(1, r.model.contacts);
  TEST_ASSERT_EQUAL_UINT32(1234, r.model.contact_ms);
  TEST_ASSERT_EQUAL_UINT32(1, r.sink.sent.size());
}

// Restart on PING: no ACK, reset request.
void test_restart_ping()
{
  Rig r(kSnSmartPanel, kIdentitySmartPanel);
  address_panel(r);
  r.model.restart = true;
  const Outcome o = r.feed(with_xor({0xAA, 0x05, 0x01}), 10);
  TEST_ASSERT_TRUE(o.reset_request);
  TEST_ASSERT_EQUAL_UINT32(0, r.sink.sent.size());
}

// Restart on STATUS: no reply, the model's status is not asked.
void test_restart_status()
{
  Rig r(kSnSmartPanel, kIdentitySmartPanel);
  address_panel(r);
  r.model.restart = true;
  const Outcome o = r.feed(with_xor({0xAA, 0x05, 0x04}), 10);
  TEST_ASSERT_TRUE(o.reset_request);
  TEST_ASSERT_EQUAL_INT(0, r.model.status_calls);
  TEST_ASSERT_EQUAL_UINT32(0, r.sink.sent.size());
}

// Restart on the own SETLOCADDR: the ACK goes out first, the link keeps the address until the owner's reset.
void test_restart_setlocaddr()
{
  Rig r(kSnSmartPanel, kIdentitySmartPanel);
  r.model.restart = true;
  const Outcome o = r.feed(setlocaddr(kSnSmartPanel, 0x05), 10);
  TEST_ASSERT_TRUE(o.reset_request);
  TEST_ASSERT_EQUAL_UINT32(1, r.sink.sent.size());
  TEST_ASSERT_EQUAL_HEX8_ARRAY(kAck.data(), r.sink.sent[0].data(), 4);
  TEST_ASSERT_EQUAL_HEX8(0x05, r.link.address());
  r.link.reset(11);
  TEST_ASSERT_EQUAL_HEX8(0xFF, r.link.address());
}

// Restart on SEEK: the reply is scheduled, the owner's reset clears it, so no reply ever follows.
void test_restart_seek()
{
  Rig r(kSnSmartPanel, kIdentitySmartPanel);
  r.model.restart = true;
  const Outcome o = r.feed(with_xor({0xAA, 0xFF, 0x08}), 10);
  TEST_ASSERT_TRUE(o.seek_scheduled);
  TEST_ASSERT_TRUE(o.reset_request);
  r.link.reset(10);
  for (uint32_t t = 10; t <= 2000; t += 10)
  {
    TEST_ASSERT_FALSE(r.link.poll(t));
  }
  TEST_ASSERT_EQUAL_UINT32(0, r.sink.sent.size());
}

// FORCE_GET_STATUS 0x0B is not a SmartPanel code: the model's status is never called with force.
void test_sp_never_forced_status()
{
  Rig r(kSnSmartPanel, kIdentitySmartPanel);
  address_panel(r);
  r.feed(with_xor({0xAA, 0x05, 0x0B}));
  r.feed(with_xor({0xAA, 0x05, 0x04}));
  TEST_ASSERT_EQUAL_INT(1, r.model.status_calls);
  TEST_ASSERT_FALSE(r.model.forced_status);
}

// IO8: the contact of a STATUS reply comes after the reply, so a restart there still sends it; the own SETLOCADDR
// sends its ACK; DFM: the contact of every frame comes first, so a restart stops a PING ACK.
void test_restart_io8_dfm()
{
  Rig io8(kSnIo8, kIdentityIo8);
  io8.model.restart = true;
  Outcome o = io8.feed(setlocaddr(kSnIo8, 0x09));
  TEST_ASSERT_TRUE(o.reset_request);
  TEST_ASSERT_EQUAL_UINT32(1, io8.sink.sent.size());
  o = io8.feed(with_xor({0xAA, 0x09, 0x04}));
  TEST_ASSERT_TRUE(o.reset_request);
  TEST_ASSERT_EQUAL_UINT32(2, io8.sink.sent.size());
  Rig dfm(kSnMini, kIdentityMini);
  dfm.model.restart = true;
  o = dfm.feed(with_xor({0xAA, 0xFF, 0x01}));
  TEST_ASSERT_TRUE(o.reset_request);
  TEST_ASSERT_EQUAL_UINT32(0, dfm.sink.sent.size());
}

// The listen-only model: receive activity changes nothing and a contact never restarts it (PING still ACKed by the
// link rule, the guard of src/tfbus refuses it).
void test_listen_module_hooks()
{
  ListenModule model;
  Sink sink;
  Link link(kSnSmartPanel, kIdentitySmartPanel, model, sink);
  Outcome last;
  for (const uint8_t b : with_xor({0xAA, 0xFF, 0x01}))
  {
    last = link.on_byte(b, 5);
  }
  TEST_ASSERT_TRUE(last.frame);
  TEST_ASSERT_FALSE(last.reset_request);
  TEST_ASSERT_EQUAL_UINT32(1, sink.sent.size());
  TEST_ASSERT_FALSE(model.on_contact(6));
}

}  // namespace

// Runs the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_activity_from_fourth_byte);
  RUN_TEST(test_activity_foreign_and_broadcast);
  RUN_TEST(test_activity_bad_xor_unknown_code);
  RUN_TEST(test_activity_long_frame);
  RUN_TEST(test_activity_not_for_io8_dfm);
  RUN_TEST(test_contact_without_restart);
  RUN_TEST(test_restart_ping);
  RUN_TEST(test_restart_status);
  RUN_TEST(test_restart_setlocaddr);
  RUN_TEST(test_restart_seek);
  RUN_TEST(test_sp_never_forced_status);
  RUN_TEST(test_restart_io8_dfm);
  RUN_TEST(test_listen_module_hooks);
  return UNITY_END();
}
