// Native tests of the SEEK reply slot of lib/tfbus/tfbus_link: the DFM delay of the MINI of the capture (V12), the
// IO8/SmartPanel slot range for every tick, the index cycle and the timer expiry of each flavor.
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_seek
#include <unity.h>

#include "tfbus_seek.h"

using namespace tfbus::link;

void setUp() {}
void tearDown() {}

namespace
{

// Serial numbers of the capture: MINI D1 F8 01 20, IO8 48 75 AB 13, SmartPanel 7B CA E6 0E.
constexpr uint32_t kSnMini = 537000145;
constexpr uint32_t kSnIo8 = 330003784;
constexpr uint32_t kSnSmartPanel = 250006139;

// V12: four SEEKs to the unaddressed MINI give 57, 50, 61, 58 ms (capture: first reply 58 ms after SEEK 1).
void test_v12_dfm_delays()
{
  SeekTimer t;
  const uint32_t want[] = {57, 50, 61, 58, 57};
  for (const uint32_t w : want)
  {
    TEST_ASSERT_TRUE(t.on_seek(Flavor::Dfm, kSnMini, 12345, true));
    TEST_ASSERT_EQUAL_UINT32(w, t.delay_ms());
  }
}

// The index cycles 1, 2, 3, 0.
void test_index_cycle()
{
  TEST_ASSERT_EQUAL_UINT8(1, next_seek_index(0));
  TEST_ASSERT_EQUAL_UINT8(2, next_seek_index(1));
  TEST_ASSERT_EQUAL_UINT8(3, next_seek_index(2));
  TEST_ASSERT_EQUAL_UINT8(0, next_seek_index(3));
}

// IO8 and SmartPanel: for every tick mod 80 and every index the delay is 10-980 ms and never a multiple of 100.
void test_slot_range_every_tick()
{
  for (const uint32_t sn : {kSnIo8, kSnSmartPanel, kSnMini, 0x00000000U, 0xFFFFFFFFU, 0x13131313U})
  {
    for (const Flavor fl : {Flavor::Io8, Flavor::SmartPanel})
    {
      for (uint32_t tick = 0; tick < 160; ++tick)
      {
        for (uint8_t i = 0; i < 4; ++i)
        {
          const uint32_t d = seek_delay_ms(fl, sn, tick, i);
          TEST_ASSERT_TRUE(d >= 10 && d <= 980);
          TEST_ASSERT_TRUE(d % 100 != 0);
          TEST_ASSERT_EQUAL_UINT32(0, d % 10);
        }
      }
    }
  }
  // Extremes: slot 0 -> 1 (10 ms); slot 79 + 19 = 98 (980 ms).
  TEST_ASSERT_EQUAL_UINT32(10, seek_delay_ms(Flavor::Io8, 0x00000000U, 0, 1));
  TEST_ASSERT_EQUAL_UINT32(980, seek_delay_ms(Flavor::Io8, 0x00001300U, 79, 1));
  // A wrapping tick is taken modulo 2^32 like the module's 32-bit sum.
  TEST_ASSERT_EQUAL_UINT32(((0xFFFFFFFFU + 0x48U) % 80 + 0x75 % 20) * 10,
                           seek_delay_ms(Flavor::Io8, kSnIo8, 0xFFFFFFFFU, 1));
}

// IO8 formula with the capture IO8 serial at tick 0: ((0 + 0x48) mod 80) + (SN1 0x75 mod 20) = 72 + 17 = 89.
void test_io8_formula()
{
  TEST_ASSERT_EQUAL_UINT32(890, seek_delay_ms(Flavor::Io8, kSnIo8, 0, 1));
  TEST_ASSERT_EQUAL_UINT32((72 + 0xAB % 20) * 10, seek_delay_ms(Flavor::Io8, kSnIo8, 0, 2));
  // Index 0: 72 + 0x48 mod 20 (12) = 84; index 3: 72 + 0x13 mod 20 (19) = 91.
  TEST_ASSERT_EQUAL_UINT32(840, seek_delay_ms(Flavor::Io8, kSnIo8, 0, 0));
  TEST_ASSERT_EQUAL_UINT32(910, seek_delay_ms(Flavor::Io8, kSnIo8, 0, 3));
  // Tick 21: ((21 + 72) mod 80) + 17 = 13 + 17 = 30, a multiple of 10, bumped to 31.
  TEST_ASSERT_EQUAL_UINT32(310, seek_delay_ms(Flavor::Io8, kSnIo8, 21, 1));
}

// The SmartPanel ignores the index (always SN1) and does not advance it.
void test_smartpanel_ignores_index()
{
  for (uint32_t tick = 0; tick < 80; ++tick)
  {
    const uint32_t d = seek_delay_ms(Flavor::SmartPanel, kSnSmartPanel, tick, 0);
    for (uint8_t i = 1; i < 4; ++i)
    {
      TEST_ASSERT_EQUAL_UINT32(d, seek_delay_ms(Flavor::SmartPanel, kSnSmartPanel, tick, i));
    }
    TEST_ASSERT_EQUAL_UINT32(d, seek_delay_ms(Flavor::Io8, kSnSmartPanel, tick, 1));
  }
  SeekTimer t;
  t.on_seek(Flavor::SmartPanel, kSnSmartPanel, 0, true);
  const uint32_t first = t.delay_ms();
  t.on_seek(Flavor::SmartPanel, kSnSmartPanel, 0, true);
  TEST_ASSERT_EQUAL_UINT32(first, t.delay_ms());
}

// An addressed SEEK starts no timer but advances the index; reset returns to index 0 and stops the timer.
void test_addressed_seek_and_reset()
{
  SeekTimer t;
  TEST_ASSERT_FALSE(t.on_seek(Flavor::Dfm, kSnMini, 0, false));
  TEST_ASSERT_FALSE(t.running());
  TEST_ASSERT_TRUE(t.on_seek(Flavor::Dfm, kSnMini, 0, true));
  TEST_ASSERT_EQUAL_UINT32(50, t.delay_ms());  // index 2
  t.reset();
  TEST_ASSERT_FALSE(t.running());
  TEST_ASSERT_FALSE(t.expired(100000));
  TEST_ASSERT_TRUE(t.on_seek(Flavor::Dfm, kSnMini, 0, true));
  TEST_ASSERT_EQUAL_UINT32(57, t.delay_ms());  // index 1 again
}

// Expiry: DFM at elapsed >= delay; IO8 and SmartPanel at elapsed > delay + 1; once only.
void test_expiry()
{
  SeekTimer d;
  d.on_seek(Flavor::Dfm, kSnMini, 1000, true);
  TEST_ASSERT_FALSE(d.expired(1056));
  TEST_ASSERT_TRUE(d.expired(1057));
  TEST_ASSERT_FALSE(d.expired(1058));
  for (const Flavor fl : {Flavor::Io8, Flavor::SmartPanel})
  {
    SeekTimer t;
    t.on_seek(fl, kSnIo8, 0, true);
    const uint32_t delay = t.delay_ms();
    TEST_ASSERT_TRUE(t.running());
    TEST_ASSERT_FALSE(t.expired(delay + 1));
    TEST_ASSERT_TRUE(t.expired(delay + 2));
    TEST_ASSERT_FALSE(t.running());
    TEST_ASSERT_FALSE(t.expired(delay + 3));
  }
  // A new SEEK restarts a running timer from its own time.
  SeekTimer r;
  r.on_seek(Flavor::Dfm, kSnMini, 0, true);
  r.on_seek(Flavor::Dfm, kSnMini, 40, true);
  TEST_ASSERT_FALSE(r.expired(57));
  TEST_ASSERT_TRUE(r.expired(90));
}

}  // namespace

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_v12_dfm_delays);
  RUN_TEST(test_index_cycle);
  RUN_TEST(test_slot_range_every_tick);
  RUN_TEST(test_io8_formula);
  RUN_TEST(test_smartpanel_ignores_index);
  RUN_TEST(test_addressed_seek_and_reset);
  RUN_TEST(test_expiry);
  return UNITY_END();
}
