// Pending port-output update tests (grenton_devices pending_updates.h, Z-933 G-02): queueing, coalescing per port,
// ClearInertia superseding queued Inertion bytes, the full queue counting lost updates, and applying each kind to the
// output state with the sequence counter it moves.
// Run: bash .claude/skills/openclu-coding/test.sh test_pending_updates
#include <unity.h>

#include <cstdint>

#include "grenton_devices.h"
#include "pending_updates.h"

namespace devices = grenton::devices;
using devices::PendingKind;
using devices::PendingUpdate;

namespace
{

constexpr uint32_t kSn = 10;
constexpr uint32_t kOtherSn = 99;

devices::Outputs s_outputs;

// Rebuilds s_outputs with one IO_MODULE_DIN_8 of serial kSn (the test fails without memory).
void make_outputs()
{
  s_outputs = devices::Outputs{};
  devices::List list;
  devices::Module *module = devices::append_module(list, "IO_MODULE_DIN_8");
  TEST_ASSERT_NOT_NULL(module);
  module->sn = kSn;
  TEST_ASSERT_TRUE(devices::refresh_outputs(list, s_outputs));
}

// Position of object `number` of `cls` in the IO_MODULE_DIN_8 port list (the test fails when it has none).
uint8_t position_of(devices::ObjectClass cls, uint8_t number)
{
  uint8_t position = 0;
  TEST_ASSERT_TRUE(devices::port_of_object("IO_MODULE_DIN_8", cls, number, position));
  return position;
}

} // namespace

// Resets the output state before every test.
void setUp()
{
  make_outputs();
}

// Frees the output state after every test.
void tearDown()
{
  devices::clear_outputs(s_outputs);
}

// An added update is queued in order.
void test_add_queues_in_order()
{
  devices::PendingUpdates<4> q;
  TEST_ASSERT_TRUE(q.add({ PendingKind::DoutValue, kSn, 1, 1.0 }));
  TEST_ASSERT_TRUE(q.add({ PendingKind::DinState, kSn, 1, 1.0 }));
  TEST_ASSERT_EQUAL_UINT32(2, q.size());
  TEST_ASSERT_EQUAL(PendingKind::DoutValue, q.at(0).kind);
  TEST_ASSERT_EQUAL(PendingKind::DinState, q.at(1).kind);
  TEST_ASSERT_EQUAL_UINT32(0, q.lost());
}

// A second update of the same port replaces the first and moves to the end.
void test_same_port_replaces_and_moves_to_end()
{
  devices::PendingUpdates<4> q;
  q.add({ PendingKind::DoutValue, kSn, 1, 1.0 });
  q.add({ PendingKind::DoutValue, kSn, 2, 1.0 });
  q.add({ PendingKind::DoutValue, kSn, 1, 0.0 });
  TEST_ASSERT_EQUAL_UINT32(2, q.size());
  TEST_ASSERT_EQUAL_UINT8(2, q.at(0).number);
  TEST_ASSERT_EQUAL_UINT8(1, q.at(1).number);
  TEST_ASSERT_TRUE(q.at(1).value == 0.0);
}

// Same number but another kind or module is a different port.
void test_other_kind_or_module_is_kept()
{
  devices::PendingUpdates<4> q;
  q.add({ PendingKind::DoutValue, kSn, 1, 1.0 });
  q.add({ PendingKind::DinState, kSn, 1, 1.0 });
  q.add({ PendingKind::DoutValue, kOtherSn, 1, 1.0 });
  TEST_ASSERT_EQUAL_UINT32(3, q.size());
}

// ClearInertia removes every queued Inertion byte and an earlier ClearInertia, keeping other updates.
void test_clear_inertia_supersedes_inertia_bytes()
{
  devices::PendingUpdates<4> q;
  q.add({ PendingKind::DinInertia, kSn, 1, 5.0 });
  q.add({ PendingKind::ClearInertia, 0, 0, 0.0 });
  q.add({ PendingKind::DoutValue, kSn, 1, 1.0 });
  q.add({ PendingKind::DinInertia, kSn, 2, 7.0 });
  q.add({ PendingKind::ClearInertia, 0, 0, 0.0 });
  TEST_ASSERT_EQUAL_UINT32(2, q.size());
  TEST_ASSERT_EQUAL(PendingKind::DoutValue, q.at(0).kind);
  TEST_ASSERT_EQUAL(PendingKind::ClearInertia, q.at(1).kind);
}

// At capacity a new port is refused and counted lost; a replacement of a queued port still fits.
void test_full_queue_counts_lost()
{
  devices::PendingUpdates<2> q;
  TEST_ASSERT_TRUE(q.add({ PendingKind::DoutValue, kSn, 1, 1.0 }));
  TEST_ASSERT_TRUE(q.add({ PendingKind::DoutValue, kSn, 2, 1.0 }));
  TEST_ASSERT_FALSE(q.add({ PendingKind::DoutValue, kSn, 3, 1.0 }));
  TEST_ASSERT_EQUAL_UINT32(1, q.lost());
  TEST_ASSERT_TRUE(q.add({ PendingKind::DoutValue, kSn, 2, 0.0 }));
  TEST_ASSERT_EQUAL_UINT32(2, q.size());
  TEST_ASSERT_EQUAL_UINT32(1, q.lost());
}

// clear() empties the queue and keeps the lost count; the queue accepts updates again.
void test_clear_keeps_lost_count()
{
  devices::PendingUpdates<1> q;
  q.add({ PendingKind::DoutValue, kSn, 1, 1.0 });
  q.add({ PendingKind::DoutValue, kSn, 2, 1.0 });
  q.clear();
  TEST_ASSERT_EQUAL_UINT32(0, q.size());
  TEST_ASSERT_EQUAL_UINT32(1, q.lost());
  TEST_ASSERT_TRUE(q.add({ PendingKind::DoutValue, kSn, 2, 1.0 }));
}

// A DOUT value lands in value[] of its port and moves the outputs counter.
void test_apply_dout_value()
{
  const devices::AppliedSeq seq = devices::apply_pending(s_outputs, { PendingKind::DoutValue, kSn, 2, 1.0 });
  TEST_ASSERT_TRUE(seq.outputs);
  TEST_ASSERT_FALSE(seq.inputs);
  TEST_ASSERT_EQUAL_INT32(1, s_outputs.modules[0].value[position_of(devices::ObjectClass::Dout, 2)]);
}

// A DIN state lands in value[] of its port and moves the inputs counter only.
void test_apply_din_state()
{
  const devices::AppliedSeq seq = devices::apply_pending(s_outputs, { PendingKind::DinState, kSn, 1, 1.0 });
  TEST_ASSERT_FALSE(seq.outputs);
  TEST_ASSERT_TRUE(seq.inputs);
  TEST_ASSERT_EQUAL_INT32(1, s_outputs.modules[0].value[position_of(devices::ObjectClass::Din, 1)]);
}

// An Inertion byte is stored and counted; ClearInertia forgets it and moves the outputs counter.
void test_apply_inertia_then_clear()
{
  const uint8_t pos = position_of(devices::ObjectClass::Din, 1);
  TEST_ASSERT_TRUE(devices::apply_pending(s_outputs, { PendingKind::DinInertia, kSn, 1, 5.0 }).outputs);
  TEST_ASSERT_EQUAL_UINT8(5, s_outputs.modules[0].inertia[pos]);
  TEST_ASSERT_EQUAL_UINT8(1, s_outputs.modules[0].inertia_seq[pos]);
  TEST_ASSERT_TRUE(devices::apply_pending(s_outputs, { PendingKind::ClearInertia, 0, 0, 0.0 }).outputs);
  TEST_ASSERT_EQUAL_UINT8(0, s_outputs.modules[0].inertia[pos]);
  TEST_ASSERT_EQUAL_UINT8(0, s_outputs.modules[0].inertia_seq[pos]);
}

// An update for a module not on the list, or a port the type lacks, is dropped and moves nothing.
void test_apply_unknown_port_moves_nothing()
{
  devices::AppliedSeq seq = devices::apply_pending(s_outputs, { PendingKind::DoutValue, kOtherSn, 1, 1.0 });
  TEST_ASSERT_FALSE(seq.outputs);
  TEST_ASSERT_FALSE(seq.inputs);
  seq = devices::apply_pending(s_outputs, { PendingKind::AoutLevel, kSn, 1, 5.0 }); // DIN_8 has no AnalogOUT
  TEST_ASSERT_FALSE(seq.outputs);
  seq = devices::apply_pending(s_outputs, { PendingKind::DinState, kOtherSn, 1, 1.0 });
  TEST_ASSERT_FALSE(seq.inputs);
}

// Runs the pending-update tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_add_queues_in_order);
  RUN_TEST(test_same_port_replaces_and_moves_to_end);
  RUN_TEST(test_other_kind_or_module_is_kept);
  RUN_TEST(test_clear_inertia_supersedes_inertia_bytes);
  RUN_TEST(test_full_queue_counts_lost);
  RUN_TEST(test_clear_keeps_lost_count);
  RUN_TEST(test_apply_dout_value);
  RUN_TEST(test_apply_din_state);
  RUN_TEST(test_apply_inertia_then_clear);
  RUN_TEST(test_apply_unknown_port_moves_nothing);
  return UNITY_END();
}
