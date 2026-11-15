// Native tests of lib/tfbus/tfbus_handoff: the sequence rules of the SmartPanel snapshot double buffer (halves, odd
// counter while writing, whole / torn copies under every writer interleaving, the retry bound, nothing published,
// the counter wrap) and the touch input events into the module model (checked constructors, LEFT / RIGHT swipes only,
// the quarter to button mapping through the model, the refused-post count), the fill pacing and the screen fallback.
// Run: bash .claude/skills/openclu-coding/test.sh test_tfbus_handoff
#include <unity.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>

#include "../../support/sp_rig.h"
#include "smartpanel_snap.h"
#include "tfbus_snap_seq.h"
#include "tfbus_sp_screen.h"
#include "tfbus_sp_input.h"

using namespace tfbus::handoff;
using namespace sprig;

void setUp() {}
void tearDown() {}

namespace
{

// --- sequence rules -------------------------------------------------------------------------------------------

// Halves: the stable one alternates with each write; the writer always names the other one; odd = writing.
void test_halves()
{
  TEST_ASSERT_EQUAL_UINT8(0, stable_half(0));
  TEST_ASSERT_EQUAL_UINT8(1, write_half(0));
  TEST_ASSERT_EQUAL_UINT8(0, stable_half(1));
  TEST_ASSERT_EQUAL_UINT8(1, stable_half(2));
  TEST_ASSERT_EQUAL_UINT8(0, write_half(2));
  TEST_ASSERT_EQUAL_UINT8(1, stable_half(3));
  TEST_ASSERT_EQUAL_UINT8(0, stable_half(4));
  TEST_ASSERT_FALSE(writing(2));
  TEST_ASSERT_TRUE(writing(3));
  TEST_ASSERT_FALSE(published(0));
  TEST_ASSERT_FALSE(published(1));
  TEST_ASSERT_TRUE(published(2));
}

// The writer: begin() odd and names the non-stable half, end() makes it the stable one.
void test_writer_steps()
{
  std::atomic<uint32_t> seq{0};
  SeqWriter w(seq);
  TEST_ASSERT_EQUAL_UINT8(1, w.begin());
  TEST_ASSERT_EQUAL_UINT32(1, seq.load());
  w.end();
  TEST_ASSERT_EQUAL_UINT32(2, seq.load());
  TEST_ASSERT_EQUAL_UINT8(1, stable_half(seq.load()));
  TEST_ASSERT_EQUAL_UINT8(0, w.begin());
  w.end();
  TEST_ASSERT_EQUAL_UINT8(0, stable_half(seq.load()));
}

// Whole / torn: since the even counter of `before`, the write into the other half may begin and end; the next begin
// is a write into the copied half.
void test_copy_whole()
{
  TEST_ASSERT_TRUE(copy_whole(2, 2));
  TEST_ASSERT_TRUE(copy_whole(2, 3));
  TEST_ASSERT_TRUE(copy_whole(2, 4));
  TEST_ASSERT_FALSE(copy_whole(2, 5));
  TEST_ASSERT_FALSE(copy_whole(2, 6));
  // A copy started while a write ran (odd): it copies the old stable half, safe until that write ended (+1).
  TEST_ASSERT_TRUE(copy_whole(3, 3));
  TEST_ASSERT_TRUE(copy_whole(3, 4));
  TEST_ASSERT_FALSE(copy_whole(3, 5));
}

// The two halves of a test buffer and the copy the reader made.
struct Buffer
{
  int halves[2] = {0, 0};
  int copy = -1;
};

// Reader before any write: nothing published, no copy.
void test_read_nothing_published()
{
  std::atomic<uint32_t> seq{0};
  uint32_t copied = 99;
  int calls = 0;
  TEST_ASSERT_FALSE(read_whole(seq, 3, [&](uint8_t, uint8_t) { ++calls; }, copied));
  TEST_ASSERT_EQUAL_INT(0, calls);
  SeqWriter w(seq);
  w.begin();
  TEST_ASSERT_FALSE(read_whole(seq, 3, [&](uint8_t, uint8_t) { ++calls; }, copied));
  TEST_ASSERT_EQUAL_INT(0, calls);
  TEST_ASSERT_EQUAL_UINT32(99, copied);
}

// Writes `value` into the writer's half (one whole write).
void write(SeqWriter &w, Buffer &b, int value)
{
  b.halves[w.begin()] = value;
  w.end();
}

// No writer meanwhile: the first attempt copies the newest value.
void test_read_quiet()
{
  std::atomic<uint32_t> seq{0};
  SeqWriter w(seq);
  Buffer b;
  write(w, b, 7);
  write(w, b, 8);
  uint32_t copied = 0;
  TEST_ASSERT_TRUE(read_whole(seq, 3, [&](uint8_t h, uint8_t) { b.copy = b.halves[h]; }, copied));
  TEST_ASSERT_EQUAL_INT(8, b.copy);
  TEST_ASSERT_EQUAL_UINT32(4, copied);
}

// A write that begins (and ends) during the copy goes into the other half: the copy is whole on the first attempt.
void test_read_one_write_during_copy()
{
  std::atomic<uint32_t> seq{0};
  SeqWriter w(seq);
  Buffer b;
  write(w, b, 1);
  uint32_t copied = 0;
  int attempts = 0;
  TEST_ASSERT_TRUE(read_whole(seq, 3, [&](uint8_t h, uint8_t) {
    ++attempts;
    b.copy = b.halves[h];
    if (attempts == 1)
    {
      write(w, b, 2);
    }
  }, copied));
  TEST_ASSERT_EQUAL_INT(1, attempts);
  TEST_ASSERT_EQUAL_INT(1, b.copy);
  TEST_ASSERT_EQUAL_UINT32(2, copied);
}

// A copy started while a write runs copies the old half; the end of that write keeps it whole.
void test_read_during_odd()
{
  std::atomic<uint32_t> seq{0};
  SeqWriter w(seq);
  Buffer b;
  write(w, b, 1);
  const uint8_t h = w.begin();
  b.halves[h] = 2;
  uint32_t copied = 0;
  TEST_ASSERT_TRUE(read_whole(seq, 3, [&](uint8_t half, uint8_t) {
    b.copy = b.halves[half];
    w.end();
  }, copied));
  TEST_ASSERT_EQUAL_INT(1, b.copy);
  TEST_ASSERT_EQUAL_UINT32(3, copied);
}

// Two writes during the first copy (the second into the copied half): torn, the second attempt is whole and newer;
// the attempt number reaches the copy function.
void test_read_retry()
{
  std::atomic<uint32_t> seq{0};
  SeqWriter w(seq);
  Buffer b;
  write(w, b, 1);
  uint32_t copied = 0;
  uint8_t last_attempt = 0;
  TEST_ASSERT_TRUE(read_whole(seq, 3, [&](uint8_t h, uint8_t attempt) {
    last_attempt = attempt;
    b.copy = b.halves[h];
    if (attempt == 0)
    {
      write(w, b, 2);
      w.begin();
    }
    else
    {
      w.end();
    }
  }, copied));
  TEST_ASSERT_EQUAL_UINT8(1, last_attempt);
  TEST_ASSERT_EQUAL_INT(2, b.copy);
}

// A writer that never lets a copy finish whole: the reader gives up after `tries` attempts.
void test_read_retry_bound()
{
  std::atomic<uint32_t> seq{0};
  SeqWriter w(seq);
  Buffer b;
  write(w, b, 1);
  uint32_t copied = 77;
  int attempts = 0;
  TEST_ASSERT_FALSE(read_whole(seq, 3, [&](uint8_t, uint8_t) {
    ++attempts;
    write(w, b, attempts);
    write(w, b, attempts);
  }, copied));
  TEST_ASSERT_EQUAL_INT(3, attempts);
  TEST_ASSERT_EQUAL_UINT32(77, copied);
}

// The counter wraps after 2^32 writes: the halves keep alternating, the write at 0 / 1 reads as nothing published.
void test_wrap()
{
  std::atomic<uint32_t> seq{0xFFFFFFFEu};
  SeqWriter w(seq);
  Buffer b;
  b.halves[stable_half(seq.load())] = 5;
  TEST_ASSERT_EQUAL_UINT8(0, w.begin());
  b.halves[0] = 6;
  w.end();
  TEST_ASSERT_EQUAL_UINT32(0, seq.load());
  TEST_ASSERT_EQUAL_UINT8(0, stable_half(seq.load()));
  uint32_t copied = 0;
  TEST_ASSERT_FALSE(read_whole(seq, 3, [&](uint8_t h, uint8_t) { b.copy = b.halves[h]; }, copied));
  write(w, b, 7);
  TEST_ASSERT_TRUE(read_whole(seq, 3, [&](uint8_t h, uint8_t) { b.copy = b.halves[h]; }, copied));
  TEST_ASSERT_EQUAL_INT(7, b.copy);
  TEST_ASSERT_TRUE(copy_whole(0xFFFFFFFEu, 0));
  TEST_ASSERT_FALSE(copy_whole(0xFFFFFFFEu, 1));
}

// --- input events ----------------------------------------------------------------------------------------------

// Keys: quarters 0..3 only.
void test_make_key()
{
  InputEvent ev;
  TEST_ASSERT_TRUE(make_key(3, true, 42, ev));
  TEST_ASSERT_EQUAL(static_cast<int>(InputKind::Key), static_cast<int>(ev.kind));
  TEST_ASSERT_EQUAL_UINT8(3, ev.arg);
  TEST_ASSERT_TRUE(ev.pressed);
  TEST_ASSERT_EQUAL_UINT32(42, ev.ms);
  InputEvent keep = make_touch(1);
  TEST_ASSERT_FALSE(make_key(4, true, 43, keep));
  TEST_ASSERT_EQUAL(static_cast<int>(InputKind::Touch), static_cast<int>(keep.kind));
}

// Swipes: LEFT (2) and RIGHT (3) become the module's gesture codes; UP (0) and DOWN (1) are not posted.
void test_make_swipe()
{
  InputEvent ev;
  TEST_ASSERT_TRUE(make_swipe(2, 5, ev));
  TEST_ASSERT_EQUAL(static_cast<int>(InputKind::Gesture), static_cast<int>(ev.kind));
  TEST_ASSERT_EQUAL_UINT8(0x08, ev.arg);
  TEST_ASSERT_TRUE(make_swipe(3, 6, ev));
  TEST_ASSERT_EQUAL_UINT8(0x10, ev.arg);
  TEST_ASSERT_EQUAL_UINT32(6, ev.ms);
  TEST_ASSERT_FALSE(make_swipe(0, 7, ev));
  TEST_ASSERT_FALSE(make_swipe(1, 7, ev));
  TEST_ASSERT_FALSE(make_swipe(4, 7, ev));
  TEST_ASSERT_EQUAL_UINT32(6, ev.ms);
}

// Touch and icon width carry their argument.
void test_make_touch_icon()
{
  const InputEvent t = make_touch(9);
  TEST_ASSERT_EQUAL(static_cast<int>(InputKind::Touch), static_cast<int>(t.kind));
  TEST_ASSERT_EQUAL_UINT32(9, t.ms);
  const InputEvent w = make_icon_width(96);
  TEST_ASSERT_EQUAL(static_cast<int>(InputKind::IconWidth), static_cast<int>(w.kind));
  TEST_ASSERT_EQUAL_UINT8(96, w.arg);
}

// Boot screens end and the configuration wait checks first at 1002 + 2002 ms (as test_tfbus_smartpanel).
constexpr uint32_t kFirstCheck = 3004;

// A buttons page 1 whose objects are buttons 4, 3, 2, 1 (quarter 0 shows button 4), pages 2..4 off, shown.
void configure_reversed(Rig &r)
{
  r.reply(setlocaddr(), 5);
  uint32_t at = 100;
  for (uint8_t o = 1; o <= 4; ++o)
  {
    r.reply(page_field(1, 3, o, {static_cast<uint8_t>(5 - o)}), at);
    at += 3;
  }
  r.reply(page_field(1, 0, 0, {1}), at);
  for (uint8_t p = 2; p <= 4; ++p)
  {
    at += 3;
    r.reply(page_field(p, 0, 0, {0}), at);
  }
  r.status(kFirstCheck + 1);
  r.run_to(3100);
}

// Quarter mapping through the model: a key event of quarter 0 presses the button of Object_1 (button 4), the release
// clears it; the other buttons stay.
void test_apply_key_maps_quarter()
{
  Rig r;
  configure_reversed(r);
  TEST_ASSERT_EQUAL_UINT8(1, r.model->shown_page());
  InputEvent ev;
  TEST_ASSERT_TRUE(make_key(0, true, 3100, ev));
  TEST_ASSERT_TRUE(apply(ev, *r.model));
  TEST_ASSERT_EQUAL_UINT8(1, r.model->button(3).value);
  TEST_ASSERT_EQUAL_UINT8(0, r.model->button(0).value);
  r.run_to(3110);
  TEST_ASSERT_TRUE(make_key(0, false, 3110, ev));
  TEST_ASSERT_TRUE(apply(ev, *r.model));
  TEST_ASSERT_EQUAL_UINT8(0, r.model->button(3).value);
}

// A swipe event reaches the model's gesture input: GestureMode 0 (default) ignores it, so the page stays; a touch
// event and an icon width change the model's input state without a status block.
void test_apply_other_kinds()
{
  Rig r;
  configure_reversed(r);
  InputEvent ev;
  TEST_ASSERT_TRUE(make_swipe(2, 3100, ev));
  TEST_ASSERT_TRUE(apply(ev, *r.model));
  TEST_ASSERT_TRUE(apply(make_touch(3100), *r.model));
  TEST_ASSERT_FALSE(r.model->proximity_measure_start(3101));
  TEST_ASSERT_TRUE(apply(make_icon_width(96), *r.model));
  TEST_ASSERT_EQUAL_UINT8(1, r.model->shown_page());
}

// Events no constructor makes are refused and change nothing.
void test_apply_refuses_bad_events()
{
  Rig r;
  configure_reversed(r);
  InputEvent ev{InputKind::Key, 4, true, 3100};
  TEST_ASSERT_FALSE(apply(ev, *r.model));
  ev = InputEvent{InputKind::Gesture, 0x01, false, 3100};
  TEST_ASSERT_FALSE(apply(ev, *r.model));
  ev = InputEvent{InputKind::Gesture, 0x20, false, 3100};
  TEST_ASSERT_FALSE(apply(ev, *r.model));
  ev = InputEvent{static_cast<InputKind>(9), 0, false, 3100};
  TEST_ASSERT_FALSE(apply(ev, *r.model));
  for (uint8_t b = 0; b < 4; ++b)
  {
    TEST_ASSERT_EQUAL_UINT8(0, r.model->button(b).value);
  }
}

// Every classified code passes apply (UP and DOWN too, should a later input post them).
void test_apply_gesture_codes()
{
  Rig r;
  configure_reversed(r);
  for (const uint8_t code : {0x02, 0x04, 0x08, 0x10})
  {
    const InputEvent ev{InputKind::Gesture, code, false, 3100};
    TEST_ASSERT_TRUE(apply(ev, *r.model));
  }
}

// A refused key, gesture or touch is a lost input; a refused icon width (retried by the screen) is not (A6-07).
void test_refused_counts_as_drop_per_kind()
{
  TEST_ASSERT_TRUE(refused_counts_as_drop(InputKind::Key));
  TEST_ASSERT_TRUE(refused_counts_as_drop(InputKind::Gesture));
  TEST_ASSERT_TRUE(refused_counts_as_drop(InputKind::Touch));
  TEST_ASSERT_FALSE(refused_counts_as_drop(InputKind::IconWidth));
}

// Refused posts are counted, accepted ones pass through.
void test_drop_count()
{
  DropCount c;
  TEST_ASSERT_TRUE(c.note(true));
  TEST_ASSERT_FALSE(c.note(false));
  TEST_ASSERT_FALSE(c.note(false));
  TEST_ASSERT_EQUAL_UINT32(2, c.dropped);
}

// --- pacing and fallback ---------------------------------------------------------------------------------------

// The first wake fills; a wake inside the interval leaves one fill pending until the interval ends; a wake after it
// fills again; no fill pending afterwards.
void test_pacer()
{
  SnapPacer p(50);
  TEST_ASSERT_EQUAL_UINT32(SnapPacer::kNone, p.ms_to_fill(0));
  TEST_ASSERT_TRUE(p.on_wake(1000));
  TEST_ASSERT_EQUAL_UINT32(SnapPacer::kNone, p.ms_to_fill(1000));
  TEST_ASSERT_FALSE(p.on_wake(1010));
  TEST_ASSERT_EQUAL_UINT32(40, p.ms_to_fill(1010));
  TEST_ASSERT_FALSE(p.on_wake(1049));
  TEST_ASSERT_EQUAL_UINT32(1, p.ms_to_fill(1049));
  TEST_ASSERT_EQUAL_UINT32(0, p.ms_to_fill(1060));
  TEST_ASSERT_TRUE(p.on_wake(1050));
  TEST_ASSERT_EQUAL_UINT32(SnapPacer::kNone, p.ms_to_fill(1050));
  TEST_ASSERT_TRUE(p.on_wake(2000));
}

// The clock wraps: the interval still counts by differences.
void test_pacer_wrap()
{
  SnapPacer p(50);
  TEST_ASSERT_TRUE(p.on_wake(0xFFFFFFF0u));
  TEST_ASSERT_FALSE(p.on_wake(0x10u));
  TEST_ASSERT_EQUAL_UINT32(18, p.ms_to_fill(0x10u));
  TEST_ASSERT_TRUE(p.on_wake(0x22u));
}

// The fallback reasons in order: another type, no model, the UART, then a missing snapshot only after the time-out.
void test_screen_fault()
{
  ScreenState s;
  TEST_ASSERT_EQUAL(static_cast<int>(ScreenFault::OtherType), static_cast<int>(screen_fault(s, 5000)));
  s.smartpanel_type = true;
  s.uart_failed = true;
  TEST_ASSERT_EQUAL(static_cast<int>(ScreenFault::NoModel), static_cast<int>(screen_fault(s, 5000)));
  s.model = true;
  TEST_ASSERT_EQUAL(static_cast<int>(ScreenFault::UartFailed), static_cast<int>(screen_fault(s, 5000)));
  s.uart_failed = false;
  s.since_start_ms = 4999;
  TEST_ASSERT_EQUAL(static_cast<int>(ScreenFault::None), static_cast<int>(screen_fault(s, 5000)));
  s.since_start_ms = 5000;
  TEST_ASSERT_EQUAL(static_cast<int>(ScreenFault::NoSnapshot), static_cast<int>(screen_fault(s, 5000)));
  s.published = true;
  TEST_ASSERT_EQUAL(static_cast<int>(ScreenFault::None), static_cast<int>(screen_fault(s, 5000)));
}

// Every fault has its Polish text, None none.
void test_screen_fault_text()
{
  TEST_ASSERT_NULL(screen_fault_text(ScreenFault::None));
  TEST_ASSERT_EQUAL_STRING("typ modułu TF-Bus inny niż SmartPanel", screen_fault_text(ScreenFault::OtherType));
  TEST_ASSERT_EQUAL_STRING("model modułu nie wystartował", screen_fault_text(ScreenFault::NoModel));
  TEST_ASSERT_EQUAL_STRING("UART TF-Bus nie wystartował", screen_fault_text(ScreenFault::UartFailed));
  TEST_ASSERT_EQUAL_STRING("model nie podał obrazu ekranu", screen_fault_text(ScreenFault::NoSnapshot));
  TEST_ASSERT_NULL(screen_fault_text(static_cast<ScreenFault>(9)));
}

// The size of one snapshot half and the host time of one fill and one copy of a configured model (reported with
// the board measurement; the host time only orders the magnitude, nothing is asserted on it).
void test_snapshot_size_and_host_time()
{
  Rig r;
  configure_reversed(r);
  auto stage = std::make_unique<::smartpanel::SmartPanelSnap>();
  auto half = std::make_unique<::smartpanel::SmartPanelSnap>();
  constexpr int kRounds = 1000;
  const auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < kRounds; ++i)
  {
    r.model->fill(*stage);
  }
  const auto t1 = std::chrono::steady_clock::now();
  for (int i = 0; i < kRounds; ++i)
  {
    ::smartpanel::snap_copy(*half, *stage);
  }
  const auto t2 = std::chrono::steady_clock::now();
  const auto ns = [](auto d) { return std::chrono::duration_cast<std::chrono::nanoseconds>(d).count() / kRounds; };
  std::printf("SmartPanelSnap %u B, host fill %lld ns, host copy %lld ns\n",
              static_cast<unsigned>(sizeof(::smartpanel::SmartPanelSnap)), static_cast<long long>(ns(t1 - t0)),
              static_cast<long long>(ns(t2 - t1)));
  TEST_ASSERT_EQUAL_UINT8(1, stage->panel.page_nr);
  TEST_ASSERT_EQUAL_UINT8(1, half->panel.page_nr);
}

} // namespace

// Runs every test of the suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_refused_counts_as_drop_per_kind);
  RUN_TEST(test_halves);
  RUN_TEST(test_writer_steps);
  RUN_TEST(test_copy_whole);
  RUN_TEST(test_read_nothing_published);
  RUN_TEST(test_read_quiet);
  RUN_TEST(test_read_one_write_during_copy);
  RUN_TEST(test_read_during_odd);
  RUN_TEST(test_read_retry);
  RUN_TEST(test_read_retry_bound);
  RUN_TEST(test_wrap);
  RUN_TEST(test_make_key);
  RUN_TEST(test_make_swipe);
  RUN_TEST(test_make_touch_icon);
  RUN_TEST(test_apply_key_maps_quarter);
  RUN_TEST(test_apply_other_kinds);
  RUN_TEST(test_apply_refuses_bad_events);
  RUN_TEST(test_apply_gesture_codes);
  RUN_TEST(test_drop_count);
  RUN_TEST(test_pacer);
  RUN_TEST(test_pacer_wrap);
  RUN_TEST(test_screen_fault);
  RUN_TEST(test_screen_fault_text);
  RUN_TEST(test_snapshot_size_and_host_time);
  return UNITY_END();
}
