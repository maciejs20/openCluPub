// Native tests of the IO_MODULE_DIN_8 model (lib/tfbus/tfbus_io8): the STATUS reply (real captured frames), the
// input latch, the voltage record, the output records with BLINK, the malformed records (A-134), DistributedLogic
// (entry, hold rule, click toggle, local group, broadcast, received events, latch re-arm), the stored groups and the
// model behind a real IO8 link.
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_io8
#include <unity.h>

#include "../../support/io8_rig.h"

using namespace io8rig;
namespace io8 = tfbus::io8;

namespace
{

// Pin sample grid of the boards (cfg::kPinSampleMs, 10 ms): an IO8 window of N 2 module samples is one grid sample.
constexpr uint8_t kGrid = 10;
// Power-on time of the model in the tests.
constexpr uint32_t kT0 = 1000;

// STATUS reply after power-on, captured from a real IO_MODULE_DIN_8 2.0.2 (test_tfbus_link capture_vectors.h): DIN 0,
// DOUT 0, no voltage record.
const Bytes kStatusIdle{ 0xAA, 0x00, 0x0A, 0x02, 0x00, 0x01, 0x01, 0x00, 0x01, 0x01, 0x01, 0x00, 0xA3 };

// The STATUS reply of `m`.
Bytes status(io8::Model &m, bool force = false)
{
  tl::Frame f;
  TEST_ASSERT_TRUE(m.on_status(force, f));
  return bytes_of(f);
}

// The STATUS reply with DIN `din`, DOUT `dout` and the 24.0 V record (0x0960).
Bytes status_with_volt(uint8_t din, uint8_t dout)
{
  return with_xor({ 0xAA, 0x00, 0x0F, 0x03, 0x00, 0x01, 0x01, din, 0x01, 0x01, 0x01, dout, 0x02, 0x02, 0x10, 0x60,
                    0x09 });
}

// The STATUS reply with DIN `din`, DOUT `dout` and no voltage record.
Bytes status_plain(uint8_t din, uint8_t dout)
{
  return with_xor({ 0xAA, 0x00, 0x0A, 0x02, 0x00, 0x01, 0x01, din, 0x01, 0x01, 0x01, dout });
}

// Applies one record at `at` (the owner's clock first, as tfbus_owner does).
tl::RecordResult apply(io8::Model &m, uint8_t type, const Bytes &data, uint32_t at = kT0)
{
  m.set_time(at);
  return m.on_record(record(type, data));
}

// Polls the model at `at` into `sink`.
void poll(io8::Model &m, Sink &sink, uint32_t at)
{
  m.poll(at, sink);
}

// A model in DL mode: no contact since kT0, ticks until more than 5000 ms passed (entry at kT0 + 5011).
uint32_t enter_dl(io8::Model &m, Sink &sink)
{
  poll(m, sink, kT0 + 5000);
  poll(m, sink, kT0 + 5011);
  TEST_ASSERT_TRUE(m.dl_active());
  return kT0 + 5011;
}

}  // namespace

// No state between tests (each test builds its own model).
void setUp() {}
// Nothing to clean up.
void tearDown() {}

// The groups round-trip through their 32-byte block; a block of another length is refused and leaves them unchanged.
void test_groups_round_trip()
{
  io8::Groups g;
  g.din[0] = 0x0102;
  g.din[7] = 1;
  g.dout[3] = 0xFEFF;
  uint8_t block[io8::kGroupsBytes];
  io8::pack_groups(g, block);
  TEST_ASSERT_EQUAL_HEX8(0x02, block[0]);
  TEST_ASSERT_EQUAL_HEX8(0x01, block[1]);
  TEST_ASSERT_EQUAL_HEX8(0xFF, block[22]);
  TEST_ASSERT_EQUAL_HEX8(0xFE, block[23]);
  io8::Groups back;
  TEST_ASSERT_TRUE(io8::unpack_groups(block, sizeof block, back));
  TEST_ASSERT_EQUAL_UINT16(0x0102, back.din[0]);
  TEST_ASSERT_EQUAL_UINT16(1, back.din[7]);
  TEST_ASSERT_EQUAL_UINT16(0xFEFF, back.dout[3]);
  io8::Groups other;
  TEST_ASSERT_FALSE(io8::unpack_groups(block, sizeof block - 1, other));
  TEST_ASSERT_FALSE(io8::unpack_groups(nullptr, sizeof block, other));
  TEST_ASSERT_EQUAL_UINT16(0, other.din[0]);
}

// After power-on the STATUS reply is the captured idle reply: DIN 0, DOUT 0, no voltage yet.
void test_status_after_power_on()
{
  io8::Model m(nullptr, kGrid, kT0);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(kStatusIdle.data(), status(m).data(), kStatusIdle.size());
  TEST_ASSERT_EQUAL_UINT32(13, status(m).size());
}

// The voltage record comes once with the first conversion more than 100 ms after tick 0 (not at 100 ms), then only on
// FORCE_GET_STATUS.
void test_voltage_once_after_first_conversion()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  poll(m, sink, kT0 + 100);
  TEST_ASSERT_TRUE(status(m) == status_plain(0, 0));
  poll(m, sink, kT0 + 101);
  TEST_ASSERT_TRUE(status(m) == status_with_volt(0, 0));
  TEST_ASSERT_TRUE(status(m) == status_plain(0, 0));
  poll(m, sink, kT0 + 5000);
  TEST_ASSERT_TRUE(status(m) == status_plain(0, 0));
}

// FORCE_GET_STATUS always carries the voltage record (18 B), also before the first conversion.
void test_force_status_has_voltage()
{
  io8::Model m(nullptr, kGrid, kT0);
  const Bytes r = status(m, true);
  TEST_ASSERT_EQUAL_UINT32(18, r.size());
  TEST_ASSERT_TRUE(r == status_with_volt(0, 0));
  TEST_ASSERT_TRUE(status(m, true) == status_with_volt(0, 0));
}

// Layout of the 18-byte reply equals a captured module reply (DIN 0x08, DOUT 0, 24.10 V) up to the voltage value.
void test_status_layout_matches_capture()
{
  const Bytes captured{ 0xAA, 0x00, 0x0F, 0x03, 0x00, 0x01, 0x01, 0x08, 0x01, 0x01, 0x01, 0x00, 0x02, 0x02, 0x10,
                        0x6A, 0x09, 0xDC };
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  m.sample(0x08, kT0);
  status(m);
  poll(m, sink, kT0 + 1);
  const Bytes ours = status(m, true);
  TEST_ASSERT_EQUAL_UINT32(captured.size(), ours.size());
  TEST_ASSERT_EQUAL_HEX8_ARRAY(captured.data(), ours.data(), 15);
}

// A changed input is reported only after a STATUS reply allowed the latch: the reply after the change still shows the
// old mask, the next one the new mask.
void test_latch_waits_for_status_reply()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  m.sample(0x00, kT0);
  status(m);
  poll(m, sink, kT0 + 1);
  m.sample(0x08, kT0 + 10);
  TEST_ASSERT_EQUAL_HEX8(0x08, m.inputs());
  TEST_ASSERT_EQUAL_HEX8(0x00, m.reported());
  poll(m, sink, kT0 + 11);
  TEST_ASSERT_EQUAL_HEX8(0x00, m.reported());
  TEST_ASSERT_TRUE(status(m) == status_plain(0x00, 0));
  poll(m, sink, kT0 + 12);
  TEST_ASSERT_EQUAL_HEX8(0x08, m.reported());
  TEST_ASSERT_TRUE(status(m) == status_plain(0x08, 0));
}

// The latch takes the filtered level at latch time: a press and release between two replies latches the release.
void test_latch_takes_level_at_latch_time()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  m.sample(0x00, kT0);
  status(m);
  poll(m, sink, kT0 + 1);
  m.sample(0x01, kT0 + 10);
  m.sample(0x00, kT0 + 20);
  status(m);
  poll(m, sink, kT0 + 21);
  TEST_ASSERT_EQUAL_HEX8(0x00, m.reported());
}

// Once latched, the change flag is clear: a reply then poll without a new change keeps the mask, and nothing is due.
void test_latch_clears_change_flag()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  m.sample(0x02, kT0);
  status(m);
  TEST_ASSERT_EQUAL_UINT32(0, m.ms_to_next_poll(kT0));
  poll(m, sink, kT0);
  TEST_ASSERT_EQUAL_HEX8(0x02, m.reported());
  status(m);
  TEST_ASSERT_TRUE(m.ms_to_next_poll(kT0) > 0);
}

// SET_INERTIA `00 ch v`: Inertion 500 ms (v 50) needs 5 active grid samples of 10 ms to rise; ACK.
void test_set_inertia_window()
{
  io8::Model m(nullptr, kGrid, kT0);
  m.sample(0x00, kT0);
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecSetInertia, { 0x00, 0x02, 50 }));
  for (uint32_t i = 0; i < 4; ++i)
  {
    m.sample(0x04, kT0 + 10 + 10 * i);
  }
  TEST_ASSERT_EQUAL_HEX8(0x00, m.inputs() & 0x04);
  m.sample(0x04, kT0 + 50);
  TEST_ASSERT_EQUAL_HEX8(0x04, m.inputs() & 0x04);
}

// SET_INERTIA of another object type is NACKed; a channel >= 8 and a record shorter than 3 bytes are skipped without
// a reply (A-134).
void test_set_inertia_refusals()
{
  io8::Model m(nullptr, kGrid, kT0);
  TEST_ASSERT_EQUAL(tl::RecordResult::Nack, apply(m, io8::kRecSetInertia, { 0x01, 0x02, 50 }));
  TEST_ASSERT_EQUAL(tl::RecordResult::Unknown, apply(m, io8::kRecSetInertia, { 0x00, 0x08, 50 }));
  TEST_ASSERT_EQUAL(tl::RecordResult::Unknown, apply(m, io8::kRecSetInertia, { 0x00, 0x02 }));
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecSetInertia, { 0x00, 0x07, 0 }));
}

// SET_OUT_ON / SET_OUT_OFF set and clear the mask bits (ACK); the next STATUS shows the commanded mask.
void test_out_on_off()
{
  io8::Model m(nullptr, kGrid, kT0);
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecSetOutOn, { 0x05 }));
  TEST_ASSERT_EQUAL_HEX8(0x05, m.outputs());
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecSetOutOff, { 0x01 }));
  TEST_ASSERT_EQUAL_HEX8(0x04, m.outputs());
  TEST_ASSERT_TRUE(status(m) == status_plain(0x00, 0x04));
  TEST_ASSERT_EQUAL(tl::RecordResult::Unknown, apply(m, io8::kRecSetOutOn, {}));
}

// BLINK `m t0 t1 t2 mode` with mode 2 toggles at once and toggles once more at the deadline (time × 10 ms from the
// request), never again.
void test_blink_toggles_once_at_deadline()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecBlink, { 0x01, 10, 0, 0, 2 }, 2000));
  TEST_ASSERT_EQUAL_HEX8(0x01, m.outputs());
  poll(m, sink, 2099);
  TEST_ASSERT_EQUAL_HEX8(0x01, m.outputs());
  poll(m, sink, 2100);
  TEST_ASSERT_EQUAL_HEX8(0x00, m.outputs());
  poll(m, sink, 2300);
  TEST_ASSERT_EQUAL_HEX8(0x00, m.outputs());
}

// BLINK modes: 0 off, 1 on, a 24-bit time (0x010000 × 10 ms) and time 0 without a deadline; only the lowest mask bit
// counts; mask 0 does nothing but is ACKed.
void test_blink_modes_and_mask()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  apply(m, io8::kRecSetOutOn, { 0x02 });
  apply(m, io8::kRecBlink, { 0x06, 0, 0, 0, 0 });
  TEST_ASSERT_EQUAL_HEX8(0x00, m.outputs());
  apply(m, io8::kRecBlink, { 0x80, 0, 0, 1, 1 }, 0);
  TEST_ASSERT_EQUAL_HEX8(0x80, m.outputs());
  poll(m, sink, 655359);
  TEST_ASSERT_EQUAL_HEX8(0x80, m.outputs());
  poll(m, sink, 655360);
  TEST_ASSERT_EQUAL_HEX8(0x00, m.outputs());
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecBlink, { 0x00, 1, 0, 0, 1 }));
  TEST_ASSERT_EQUAL_HEX8(0x00, m.outputs());
  TEST_ASSERT_EQUAL(tl::RecordResult::Unknown, apply(m, io8::kRecBlink, { 0x01, 1, 0, 0 }));
}

// SET_OUT_ON / OFF of an output cancel its BLINK deadline; a new BLINK replaces it.
void test_out_on_cancels_blink()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  apply(m, io8::kRecBlink, { 0x01, 10, 0, 0, 2 }, 2000);
  apply(m, io8::kRecSetOutOn, { 0x01 }, 2050);
  poll(m, sink, 2200);
  TEST_ASSERT_EQUAL_HEX8(0x01, m.outputs());
  apply(m, io8::kRecBlink, { 0x01, 10, 0, 0, 0 }, 3000);
  apply(m, io8::kRecBlink, { 0x01, 50, 0, 0, 0 }, 3010);
  poll(m, sink, 3100);
  TEST_ASSERT_EQUAL_HEX8(0x00, m.outputs());
  poll(m, sink, 3510);
  TEST_ASSERT_EQUAL_HEX8(0x01, m.outputs());
}

// SET_VOLTAGE_TYPE and SET_FREQUENCY are stored without effect (A-133); a channel >= 8 is ACKed and stores nothing;
// SET_VOLTAGE_VALUE is ACK only; an unknown record type gets no reply.
void test_stored_settings_and_unknown()
{
  io8::Model m(nullptr, kGrid, kT0);
  TEST_ASSERT_EQUAL_UINT8(50, m.mains_hz());
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecSetVoltageType, { 3, 1 }));
  TEST_ASSERT_EQUAL_HEX8(0x08, m.direct_mask());
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecSetVoltageType, { 3, 0 }));
  TEST_ASSERT_EQUAL_HEX8(0x00, m.direct_mask());
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecSetVoltageType, { 8, 1 }));
  TEST_ASSERT_EQUAL_HEX8(0x00, m.direct_mask());
  TEST_ASSERT_EQUAL(tl::RecordResult::Unknown, apply(m, io8::kRecSetVoltageType, { 3 }));
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecSetFrequency, { 60 }));
  TEST_ASSERT_EQUAL_UINT8(60, m.mains_hz());
  TEST_ASSERT_EQUAL(tl::RecordResult::Unknown, apply(m, io8::kRecSetFrequency, {}));
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecSetVoltageValue, { 0, 24 }));
  TEST_ASSERT_EQUAL(tl::RecordResult::Unknown, apply(m, 0x05, { 1 }));
}

// DL mode starts on the first tick more than 5000 ms after the last contact (not at 5000 ms); a contact ends it.
void test_dl_entry_and_contact()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  poll(m, sink, kT0 + 5000);
  TEST_ASSERT_FALSE(m.dl_active());
  poll(m, sink, kT0 + 5011);
  TEST_ASSERT_TRUE(m.dl_active());
  TEST_ASSERT_FALSE(m.on_contact(kT0 + 6000));
  TEST_ASSERT_FALSE(m.dl_active());
  poll(m, sink, kT0 + 11000);
  TEST_ASSERT_FALSE(m.dl_active());
  poll(m, sink, kT0 + 11011);
  TEST_ASSERT_TRUE(m.dl_active());
}

// The DL tick runs only when more than 10 ms passed since the last one: the entry waits for the tick.
void test_dl_tick_period()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  poll(m, sink, kT0 + 4995);
  poll(m, sink, kT0 + 5005);
  TEST_ASSERT_FALSE(m.dl_active());
  poll(m, sink, kT0 + 5006);
  TEST_ASSERT_TRUE(m.dl_active());
}

// Local group: a press held more than 200 ms switches the own output of the same number on (input and output in
// group 1), the release switches it off.
void test_dl_hold_local_group()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  apply(m, io8::kRecSetSmGroup, { 2, 0, 1, 0 });
  apply(m, io8::kRecSetSmGroup, { 2, 1, 1, 0 });
  uint32_t t = enter_dl(m, sink);
  m.sample(0x04, t);
  poll(m, sink, t + 199);
  poll(m, sink, t + 200);
  TEST_ASSERT_EQUAL_HEX8(0x00, m.outputs());
  poll(m, sink, t + 211);
  TEST_ASSERT_EQUAL_HEX8(0x04, m.outputs());
  m.sample(0x00, t + 400);
  poll(m, sink, t + 411);
  TEST_ASSERT_EQUAL_HEX8(0x00, m.outputs());
  TEST_ASSERT_EQUAL_UINT32(0, sink.sent.size());
}

// A click (release within 200 ms) toggles the output's DL state: on, then off; an output without group 1 stays.
void test_dl_click_toggles()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  apply(m, io8::kRecSetSmGroup, { 0, 0, 1, 0 });
  apply(m, io8::kRecSetSmGroup, { 0, 1, 1, 0 });
  apply(m, io8::kRecSetSmGroup, { 1, 0, 1, 0 });
  uint32_t t = enter_dl(m, sink);
  m.sample(0x03, t);
  m.sample(0x00, t + 100);
  poll(m, sink, t + 112);
  TEST_ASSERT_EQUAL_HEX8(0x01, m.outputs());
  m.sample(0x01, t + 300);
  m.sample(0x00, t + 500);
  poll(m, sink, t + 512);
  TEST_ASSERT_EQUAL_HEX8(0x00, m.outputs());
}

// Broadcast group: the event goes out as `AA FF F1 g_lo g_hi ev XOR` and drives the own outputs of that group; a group
// at or above 0xFF00 is broadcast but drives no own output.
void test_dl_broadcast_group()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  apply(m, io8::kRecSetSmGroup, { 0, 0, 0x00, 0x01 });
  apply(m, io8::kRecSetSmGroup, { 5, 1, 0x00, 0x01 });
  apply(m, io8::kRecSetSmGroup, { 1, 0, 0x00, 0xFF });
  apply(m, io8::kRecSetSmGroup, { 6, 1, 0x00, 0xFF });
  uint32_t t = enter_dl(m, sink);
  m.sample(0x01, t);
  poll(m, sink, t + 211);
  TEST_ASSERT_EQUAL_UINT32(1, sink.sent.size());
  TEST_ASSERT_TRUE(sink.sent[0] == with_xor({ 0xAA, 0xFF, 0xF1, 0x00, 0x01, 0x01 }));
  TEST_ASSERT_EQUAL_HEX8(0x20, m.outputs());
  m.sample(0x03, t + 220);
  poll(m, sink, t + 440);
  TEST_ASSERT_EQUAL_UINT32(2, sink.sent.size());
  TEST_ASSERT_TRUE(sink.sent[1] == with_xor({ 0xAA, 0xFF, 0xF1, 0x00, 0xFF, 0x01 }));
  TEST_ASSERT_EQUAL_HEX8(0x20, m.outputs());
}

// A received 0xF1 event applies only in DL mode and only to own outputs of that group (2..0xFEFF); group 1 and an
// unknown event do nothing.
void test_dl_event_received()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  apply(m, io8::kRecSetSmGroup, { 4, 1, 0x34, 0x12 });
  apply(m, io8::kRecSetSmGroup, { 3, 1, 1, 0 });
  m.on_dl_event(0x1234, io8::kDlOn);
  TEST_ASSERT_EQUAL_HEX8(0x00, m.outputs());
  enter_dl(m, sink);
  m.on_dl_event(0x1234, io8::kDlOn);
  TEST_ASSERT_EQUAL_HEX8(0x10, m.outputs());
  m.on_dl_event(0x1234, 3);
  TEST_ASSERT_EQUAL_HEX8(0x10, m.outputs());
  m.on_dl_event(0x1234, io8::kDlToggle);
  TEST_ASSERT_EQUAL_HEX8(0x00, m.outputs());
  m.on_dl_event(1, io8::kDlOn);
  TEST_ASSERT_EQUAL_HEX8(0x00, m.outputs());
}

// In DL mode every tick re-arms the latch, so the reported mask follows the inputs without a STATUS reply.
void test_dl_rearms_latch()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  uint32_t t = enter_dl(m, sink);
  poll(m, sink, t + 11);
  m.sample(0x40, t + 20);
  poll(m, sink, t + 22);
  poll(m, sink, t + 33);
  TEST_ASSERT_EQUAL_HEX8(0x40, m.reported());
}

// SET_SM_GROUP stores the group (ACK) and the groups are handed over once, on the first tick more than 500 ms after
// the last change; an equal value later causes no save.
void test_group_save_after_delay()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecSetSmGroup, { 7, 1, 0x02, 0x00 }, 2000));
  TEST_ASSERT_EQUAL_UINT16(2, m.groups().dout[7]);
  io8::Groups g;
  poll(m, sink, 2500);
  TEST_ASSERT_FALSE(m.take_groups(g));
  poll(m, sink, 2511);
  TEST_ASSERT_TRUE(m.take_groups(g));
  TEST_ASSERT_EQUAL_UINT16(2, g.dout[7]);
  TEST_ASSERT_FALSE(m.take_groups(g));
  apply(m, io8::kRecSetSmGroup, { 7, 1, 0x02, 0x00 }, 3000);
  poll(m, sink, 3600);
  TEST_ASSERT_FALSE(m.take_groups(g));
}

// SET_SM_GROUP of a channel >= 8 or a kind other than 0/1 is ACKed and stores nothing; a short record is skipped
// without a reply (A-134).
void test_group_refusals()
{
  io8::Model m(nullptr, kGrid, kT0);
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecSetSmGroup, { 8, 0, 5, 0 }));
  TEST_ASSERT_EQUAL(tl::RecordResult::Ack, apply(m, io8::kRecSetSmGroup, { 0, 2, 5, 0 }));
  TEST_ASSERT_EQUAL(tl::RecordResult::Unknown, apply(m, io8::kRecSetSmGroup, { 0, 0, 5 }));
  for (uint8_t i = 0; i < io8::kChannels; ++i)
  {
    TEST_ASSERT_EQUAL_UINT16(0, m.groups().din[i]);
    TEST_ASSERT_EQUAL_UINT16(0, m.groups().dout[i]);
  }
}

// The stored groups are in effect after power-on; a reset reloads them and loses a change not yet saved, and clears
// outputs, inputs and DL mode.
void test_reset_reloads_stored_groups()
{
  io8::Groups stored;
  stored.din[1] = 9;
  io8::Model m(&stored, kGrid, kT0);
  Sink sink;
  TEST_ASSERT_EQUAL_UINT16(9, m.groups().din[1]);
  apply(m, io8::kRecSetOutOn, { 0xFF });
  const uint32_t t = enter_dl(m, sink);
  apply(m, io8::kRecSetSmGroup, { 1, 0, 3, 0 }, t);
  poll(m, sink, t + 400);
  m.reset(t + 450);
  TEST_ASSERT_EQUAL_UINT16(9, m.groups().din[1]);
  TEST_ASSERT_EQUAL_HEX8(0x00, m.outputs());
  TEST_ASSERT_FALSE(m.dl_active());
  TEST_ASSERT_EQUAL_UINT32(t + 450, m.tick_origin());
  TEST_ASSERT_TRUE(status(m) == kStatusIdle);
}

// Persisted groups: a saved block packed, a fresh model built from the unpacked block has the same groups.
void test_groups_save_then_fresh_model()
{
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  apply(m, io8::kRecSetSmGroup, { 3, 0, 0x22, 0x11 }, kT0);
  apply(m, io8::kRecSetSmGroup, { 6, 1, 0x01, 0x00 }, kT0);
  poll(m, sink, kT0 + 511);
  io8::Groups saved;
  TEST_ASSERT_TRUE(m.take_groups(saved));
  uint8_t block[io8::kGroupsBytes];
  io8::pack_groups(saved, block);
  io8::Groups loaded;
  TEST_ASSERT_TRUE(io8::unpack_groups(block, sizeof block, loaded));
  io8::Model fresh(&loaded, kGrid, 50000);
  TEST_ASSERT_EQUAL_UINT16(0x1122, fresh.groups().din[3]);
  TEST_ASSERT_EQUAL_UINT16(1, fresh.groups().dout[6]);
}

// Behind a real IO8 link: SETLOCADDR, a captured SET_OUT_ON record frame (ACK, output 1 on) and STATUS (the reply with
// DOUT 1).
void test_model_behind_link()
{
  constexpr uint32_t kSn = 0x01020304;
  io8::Model m(nullptr, kGrid, kT0);
  Sink sink;
  tl::Link link(kSn, tl::kIdentityIo8, m, sink, kT0);
  const Bytes setaddr = with_xor({ 0xAA, 0xFF, 0x02, 0x04, 0x03, 0x02, 0x01, 0x0A });
  const Bytes out_on{ 0xAA, 0x0A, 0xF0, 0x06, 0x01, 0x08, 0x01, 0x01, 0x01, 0x5E };
  const Bytes stat = with_xor({ 0xAA, 0x0A, 0x04 });
  for (const Bytes *f : { &setaddr, &out_on, &stat })
  {
    for (const uint8_t b : *f)
    {
      m.set_time(kT0 + 5);
      link.on_byte(b, kT0 + 5);
    }
  }
  TEST_ASSERT_EQUAL_UINT32(3, sink.sent.size());
  TEST_ASSERT_TRUE(sink.sent[1] == (Bytes{ 0xAA, 0x00, 0x01, 0xAB }));
  TEST_ASSERT_TRUE(sink.sent[2] == status_plain(0x00, 0x01));
}

// Runs the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_groups_round_trip);
  RUN_TEST(test_status_after_power_on);
  RUN_TEST(test_voltage_once_after_first_conversion);
  RUN_TEST(test_force_status_has_voltage);
  RUN_TEST(test_status_layout_matches_capture);
  RUN_TEST(test_latch_waits_for_status_reply);
  RUN_TEST(test_latch_takes_level_at_latch_time);
  RUN_TEST(test_latch_clears_change_flag);
  RUN_TEST(test_set_inertia_window);
  RUN_TEST(test_set_inertia_refusals);
  RUN_TEST(test_out_on_off);
  RUN_TEST(test_blink_toggles_once_at_deadline);
  RUN_TEST(test_blink_modes_and_mask);
  RUN_TEST(test_out_on_cancels_blink);
  RUN_TEST(test_stored_settings_and_unknown);
  RUN_TEST(test_dl_entry_and_contact);
  RUN_TEST(test_dl_tick_period);
  RUN_TEST(test_dl_hold_local_group);
  RUN_TEST(test_dl_click_toggles);
  RUN_TEST(test_dl_broadcast_group);
  RUN_TEST(test_dl_event_received);
  RUN_TEST(test_dl_rearms_latch);
  RUN_TEST(test_group_save_after_delay);
  RUN_TEST(test_group_refusals);
  RUN_TEST(test_reset_reloads_stored_groups);
  RUN_TEST(test_groups_save_then_fresh_model);
  RUN_TEST(test_model_behind_link);
  return UNITY_END();
}
