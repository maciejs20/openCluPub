// Tests pinning the decisions of the Grenton task loop (lib/clu/grenton_task_loop/task_loop.h):
// delay calculation, operator request priority, discovery, refresh_modules and refresh_config timing,
// object settings save interval, TFTP close check, Lua heap denied logging, Lua advance
// condition, storage snapshot condition, port input drain condition.
// Written against the behaviour of the single task() function before it was split (Z-100 part 2).
// Run: bash .claude/skills/openclu-coding/test.sh test_grenton_task_loop

#include <unity.h>

#include <initializer_list>

#include "loop_meter.h"
#include "task_loop.h"

using namespace grenton::task_loop;

// Request values from grenton::Request (src/grenton/grenton.h)
// Forget = 1 << 0, Reload = 1 << 1
// Bit values of grenton::Request in src/grenton/grenton.h (Reload = 1, Forget = 2); the firmware passes
// the enum values, the test uses the same numbers.
constexpr std::uint8_t kRequestReload = 1u;
constexpr std::uint8_t kRequestForget = 2u;

// Unity hooks: nothing to set up.
void setUp()
{
}

// Unity hooks: nothing to tear down.
void tearDown()
{
}

// ---- compute_loop_delay -------------------------------------------------------------------------

// Max loop delay when nothing is pending.
void test_delay_max_when_nothing_pending()
{
  LoopDelayInput in;
  in.now = 1000;
  in.max_loop_ms = 100;
  in.discovery_armed = false;
  in.refresh_modules_armed = false;
  TEST_ASSERT_EQUAL(100u, compute_loop_delay(in));
}

// Discovery armed shortens the delay to the remaining time.
void test_delay_discovery_shortens()
{
  LoopDelayInput in;
  in.now = 1000;
  in.max_loop_ms = 100;
  in.discovery_armed = true;
  in.discovery_send_at = 1050; // 50 ms from now
  in.refresh_modules_armed = false;
  TEST_ASSERT_EQUAL(50u, compute_loop_delay(in));
}

// Discovery time already passed -> minimum 1 ms delay.
void test_delay_discovery_past_returns_one()
{
  LoopDelayInput in;
  in.now = 1000;
  in.max_loop_ms = 100;
  in.discovery_armed = true;
  in.discovery_send_at = 900; // 100 ms ago
  in.refresh_modules_armed = false;
  TEST_ASSERT_EQUAL(1u, compute_loop_delay(in));
}

// Discovery exactly at the limit -> that limit.
void test_delay_discovery_at_limit()
{
  LoopDelayInput in;
  in.now = 1000;
  in.max_loop_ms = 100;
  in.discovery_armed = true;
  in.discovery_send_at = 1100; // exactly 100 ms
  in.refresh_modules_armed = false;
  TEST_ASSERT_EQUAL(100u, compute_loop_delay(in));
}

// Refresh modules shortens delay when no discovery waiting.
void test_delay_refresh_modules_shortens()
{
  LoopDelayInput in;
  in.now = 1000;
  in.max_loop_ms = 100;
  in.discovery_armed = false;
  in.refresh_modules_armed = true;
  in.refresh_modules_left_ms = 30;
  TEST_ASSERT_EQUAL(30u, compute_loop_delay(in));
}

// Refresh modules does not shorten when discovery is armed (discovery wins).
void test_delay_refresh_modules_ignored_when_discovery_armed()
{
  LoopDelayInput in;
  in.now = 1000;
  in.max_loop_ms = 100;
  in.discovery_armed = true;
  in.discovery_send_at = 1050; // 50 ms
  in.refresh_modules_armed = true;
  in.refresh_modules_left_ms = 10; // would be shorter, but discovery wins
  TEST_ASSERT_EQUAL(50u, compute_loop_delay(in));
}

// Refresh modules at 1 ms when left_ms is 0 (minimum).
void test_delay_refresh_modules_zero_becomes_one()
{
  LoopDelayInput in;
  in.now = 1000;
  in.max_loop_ms = 100;
  in.discovery_armed = false;
  in.refresh_modules_armed = true;
  in.refresh_modules_left_ms = 0;
  TEST_ASSERT_EQUAL(1u, compute_loop_delay(in));
}

// A pending DOUT module deadline (Z-501) shortens the sleep to its end; 0 left gives the minimum 1 ms,
// a deadline after the maximum keeps the maximum.
void test_delay_module_deadline_shortens()
{
  LoopDelayInput in;
  in.now = 1000;
  in.max_loop_ms = 100;
  in.module_due_left_ms = 60;
  TEST_ASSERT_EQUAL(60u, compute_loop_delay(in));
  in.module_due_left_ms = 0;
  TEST_ASSERT_EQUAL(1u, compute_loop_delay(in));
  in.module_due_left_ms = 100;
  TEST_ASSERT_EQUAL(100u, compute_loop_delay(in));
  in.module_due_left_ms = 500;
  TEST_ASSERT_EQUAL(100u, compute_loop_delay(in));
}

// ---- decide_operator_request --------------------------------------------------------------------

// Regression (review of 0.1.221): the value 1 is Reload in grenton::Request; it must never forget the project.
void test_operator_request_reload_value_one_is_not_forget()
{
  TEST_ASSERT_EQUAL(RequestAction::Reload, decide_operator_request(1u, 2u, 1u));
}


// Forget has priority over Reload.
void test_operator_forget_wins_over_reload()
{
  constexpr std::uint8_t both = kRequestForget | kRequestReload;
  TEST_ASSERT_EQUAL(RequestAction::Forget, decide_operator_request(both, kRequestForget, kRequestReload));
}

// Only Forget -> Forget.
void test_operator_only_forget()
{
  TEST_ASSERT_EQUAL(RequestAction::Forget, decide_operator_request(kRequestForget, kRequestForget, kRequestReload));
}

// Only Reload -> Reload.
void test_operator_only_reload()
{
  TEST_ASSERT_EQUAL(RequestAction::Reload, decide_operator_request(kRequestReload, kRequestForget, kRequestReload));
}

// No request -> None.
void test_operator_none()
{
  TEST_ASSERT_EQUAL(RequestAction::None, decide_operator_request(0, kRequestForget, kRequestReload));
}

// ---- should_send_discovery ----------------------------------------------------------------------

// Armed, socket open, time reached -> true.
void test_send_discovery_ready()
{
  TEST_ASSERT_TRUE(should_send_discovery(true, 5, 1000, 900));
}

// Not armed -> false.
void test_send_discovery_not_armed()
{
  TEST_ASSERT_FALSE(should_send_discovery(false, 5, 1000, 900));
}

// Socket closed -> false.
void test_send_discovery_socket_closed()
{
  TEST_ASSERT_FALSE(should_send_discovery(true, -1, 1000, 900));
}

// Time not reached -> false.
void test_send_discovery_time_not_reached()
{
  TEST_ASSERT_FALSE(should_send_discovery(true, 5, 1000, 1100));
}

// Time exactly reached -> true.
void test_send_discovery_time_exact()
{
  TEST_ASSERT_TRUE(should_send_discovery(true, 5, 1000, 1000));
}

// ---- config_json_due ----------------------------------------------------------------------------

// Not armed: never due; armed: due only strictly after 1000 ms (1000 exactly is not), also across the clock wrap.
void test_config_json_due()
{
  TEST_ASSERT_FALSE(config_json_due(false, 0, 5000));
  TEST_ASSERT_FALSE(config_json_due(true, 100, 1100));
  TEST_ASSERT_TRUE(config_json_due(true, 100, 1101));
  TEST_ASSERT_FALSE(config_json_due(true, 0xFFFFFF00u, 0x000002E8u));
  TEST_ASSERT_TRUE(config_json_due(true, 0xFFFFFF00u, 0x000002E9u));
}

// ---- should_send_refresh_modules ----------------------------------------------------------------

// Step returned true, socket open -> true.
void test_send_refresh_modules_ready()
{
  TEST_ASSERT_TRUE(should_send_refresh_modules(true, 5));
}

// Step returned false -> false.
void test_send_refresh_modules_step_false()
{
  TEST_ASSERT_FALSE(should_send_refresh_modules(false, 5));
}

// Socket closed -> false.
void test_send_refresh_modules_socket_closed()
{
  TEST_ASSERT_FALSE(should_send_refresh_modules(true, -1));
}

// ---- should_log_lua_heap_denied -----------------------------------------------------------------

// First time denied > 0 -> true, last_seen updated.
void test_log_lua_heap_first_time()
{
  std::uint32_t last_seen = 0;
  TEST_ASSERT_TRUE(should_log_lua_heap_denied(last_seen, 5));
  TEST_ASSERT_EQUAL(5u, last_seen);
}

// Already seen same count -> false.
void test_log_lua_heap_already_seen()
{
  std::uint32_t last_seen = 5;
  TEST_ASSERT_FALSE(should_log_lua_heap_denied(last_seen, 5));
  TEST_ASSERT_EQUAL(5u, last_seen);
}

// Denied went back to 0 -> false, last_seen updated to 0.
void test_log_lua_heap_back_to_zero()
{
  std::uint32_t last_seen = 5;
  TEST_ASSERT_FALSE(should_log_lua_heap_denied(last_seen, 0));
  TEST_ASSERT_EQUAL(0u, last_seen);
}

// Denied increased -> false (only first transition from 0 logs).
void test_log_lua_heap_increased()
{
  std::uint32_t last_seen = 5;
  TEST_ASSERT_FALSE(should_log_lua_heap_denied(last_seen, 10));
  TEST_ASSERT_EQUAL(10u, last_seen);
}

// ---- should_log_flag_rise ----------------------------------------------------------------------

// false -> true logs once; the flag staying true does not log again.
void test_flag_rise_logs_once_while_set()
{
  bool last_seen = false;
  TEST_ASSERT_TRUE(should_log_flag_rise(last_seen, true));
  TEST_ASSERT_TRUE(last_seen);
  TEST_ASSERT_FALSE(should_log_flag_rise(last_seen, true));
  TEST_ASSERT_TRUE(last_seen);
}

// A cleared flag re-arms the warning: the next rise logs again.
void test_flag_rise_rearmed_after_clear()
{
  bool last_seen = true;
  TEST_ASSERT_FALSE(should_log_flag_rise(last_seen, false));
  TEST_ASSERT_FALSE(last_seen);
  TEST_ASSERT_TRUE(should_log_flag_rise(last_seen, true));
}

// A flag that was never set never logs.
void test_flag_rise_never_set()
{
  bool last_seen = false;
  TEST_ASSERT_FALSE(should_log_flag_rise(last_seen, false));
  TEST_ASSERT_FALSE(last_seen);
}

// ---- should_log_count_rise ---------------------------------------------------------------------

// A new occurrence logs once; the same count on the next pass does not log again.
void test_count_rise_logs_each_new_occurrence_once()
{
  std::uint32_t last_seen = 0;
  TEST_ASSERT_FALSE(should_log_count_rise(last_seen, 0));
  TEST_ASSERT_TRUE(should_log_count_rise(last_seen, 1));
  TEST_ASSERT_EQUAL_UINT32(1, last_seen);
  TEST_ASSERT_FALSE(should_log_count_rise(last_seen, 1));
  TEST_ASSERT_TRUE(should_log_count_rise(last_seen, 3));
  TEST_ASSERT_EQUAL_UINT32(3, last_seen);
  // A reset (new project) does not log; the next rise from there does.
  TEST_ASSERT_FALSE(should_log_count_rise(last_seen, 0));
  TEST_ASSERT_EQUAL_UINT32(0, last_seen);
  TEST_ASSERT_TRUE(should_log_count_rise(last_seen, 1));
}

// ---- should_advance_lua -------------------------------------------------------------------------

// VM exists and scripts loaded -> true.
void test_advance_lua_yes()
{
  TEST_ASSERT_TRUE(should_advance_lua(true, true));
}

// VM missing -> false.
void test_advance_lua_no_vm()
{
  TEST_ASSERT_FALSE(should_advance_lua(false, true));
}

// Scripts not loaded -> false.
void test_advance_lua_not_loaded()
{
  TEST_ASSERT_FALSE(should_advance_lua(true, false));
}

// ---- should_take_storage_snapshot ---------------------------------------------------------------

// All conditions met -> true.
void test_storage_snapshot_all_ok()
{
  TEST_ASSERT_TRUE(should_take_storage_snapshot(true, true, true));
}

// Files not OK -> false.
void test_storage_snapshot_files_not_ok()
{
  TEST_ASSERT_FALSE(should_take_storage_snapshot(false, true, true));
}

// Scripts not loaded -> false.
void test_storage_snapshot_not_loaded()
{
  TEST_ASSERT_FALSE(should_take_storage_snapshot(true, false, true));
}

// Buffer unavailable -> false.
void test_storage_snapshot_no_buffer()
{
  TEST_ASSERT_FALSE(should_take_storage_snapshot(true, true, false));
}

// ---- should_deliver_port_input ------------------------------------------------------------------

// VM exists and opened -> true.
void test_deliver_port_input_yes()
{
  TEST_ASSERT_TRUE(should_deliver_port_input(true, true));
}

// VM missing -> false.
void test_deliver_port_input_no_vm()
{
  TEST_ASSERT_FALSE(should_deliver_port_input(false, true));
}

// VM not opened -> false.
void test_deliver_port_input_not_opened()
{
  TEST_ASSERT_FALSE(should_deliver_port_input(true, false));
}

// ---- request_accepted (Z-152) -------------------------------------------------------------------

// Good read of a running task: accepted.
void test_request_accepted_running()
{
  TEST_ASSERT_TRUE(request_accepted(true, true));
}

// Good read of a task that does not run: refused (503 on the page).
void test_request_refused_not_running()
{
  TEST_ASSERT_FALSE(request_accepted(true, false));
}

// Lock wait ran out: the empty copy says "not running", but the request is still recorded.
void test_request_accepted_on_lock_timeout()
{
  TEST_ASSERT_TRUE(request_accepted(false, false));
}

// ---- drain_step (Z-156) -------------------------------------------------------------------------

// Below the budget the drain goes on, at the budget and above it stops.
void test_drain_step_budget_boundary()
{
  TEST_ASSERT_EQUAL(DrainStep::Continue, drain_step(1000, 1099, 100));
  TEST_ASSERT_EQUAL(DrainStep::Stop, drain_step(1000, 1100, 100));
  TEST_ASSERT_EQUAL(DrainStep::Stop, drain_step(1000, 6000, 100));
}

// The elapsed time is counted across the millis() wrap.
void test_drain_step_across_wrap()
{
  TEST_ASSERT_EQUAL(DrainStep::Continue, drain_step(0xFFFFFFF0u, 0x00000050u, 100));
  TEST_ASSERT_EQUAL(DrainStep::Stop, drain_step(0xFFFFFFF0u, 0x00000054u, 100));
}

// A datagram with data is handled, an empty one is consumed and skipped, an error ends the pass.
void test_recv_step_results()
{
  TEST_ASSERT_EQUAL(RecvStep::Handle, recv_step(1));
  TEST_ASSERT_EQUAL(RecvStep::Handle, recv_step(1472));
  TEST_ASSERT_EQUAL(RecvStep::Skip, recv_step(0));
  TEST_ASSERT_EQUAL(RecvStep::Done, recv_step(-1));
}

// Only the temp → the temp is read; both → the file is read and the temp removed; only the file → the file;
// none →
// missing.
void test_pick_temp_file()
{
  TempPick p = pick_temp_file(false, true);
  TEST_ASSERT_EQUAL(TempSource::Temp, p.source);
  TEST_ASSERT_FALSE(p.remove_temp);
  p = pick_temp_file(true, true);
  TEST_ASSERT_EQUAL(TempSource::Main, p.source);
  TEST_ASSERT_TRUE(p.remove_temp);
  p = pick_temp_file(true, false);
  TEST_ASSERT_EQUAL(TempSource::Main, p.source);
  TEST_ASSERT_FALSE(p.remove_temp);
  p = pick_temp_file(false, false);
  TEST_ASSERT_EQUAL(TempSource::Missing, p.source);
  TEST_ASSERT_FALSE(p.remove_temp);
}

// ---- PublishGate (Z-104) ------------------------------------------------------------------------

// The first pass publishes, also at clock 0.
void test_publish_gate_first_pass_due()
{
  const PublishGate gate(1000);
  TEST_ASSERT_TRUE(gate.due(0));
}

// After a publication the loop waits the whole interval: 999 ms not due, 1000 ms due.
void test_publish_gate_interval_boundary()
{
  PublishGate gate(1000);
  gate.note_published(5000);
  TEST_ASSERT_FALSE(gate.due(5000));
  TEST_ASSERT_FALSE(gate.due(5999));
  TEST_ASSERT_TRUE(gate.due(6000));
}

// An event publication restarts the interval.
void test_publish_gate_event_restarts_interval()
{
  PublishGate gate(1000);
  gate.note_published(1000);
  gate.note_published(1800);
  TEST_ASSERT_FALSE(gate.due(2000));
  TEST_ASSERT_TRUE(gate.due(2800));
}

// The interval is counted across the millis() wrap.
void test_publish_gate_across_wrap()
{
  PublishGate gate(1000);
  gate.note_published(0xFFFFFF00u);
  TEST_ASSERT_FALSE(gate.due(0x000002E7u));
  TEST_ASSERT_TRUE(gate.due(0x000002E8u));
}

// Runs the tests.
// ---- refresh_config answer ---------------------------------------------------------------------

// The answer is due 1500 ms after the request (handle_config_generate _time_delay(1500), dump 0xc455c): not at
// 1499 ms, at 1500 ms; not without a socket or when not armed; across the millis() wrap.
void test_refresh_config_due_after_1500_ms()
{
  TEST_ASSERT_EQUAL_UINT32(1500u, kRefreshConfigDelayMs);
  const std::uint32_t at = refresh_config_send_at(10000);
  TEST_ASSERT_EQUAL_UINT32(11500u, at);
  TEST_ASSERT_FALSE(should_send_refresh_config(true, 3, 11499, at));
  TEST_ASSERT_TRUE(should_send_refresh_config(true, 3, 11500, at));
  TEST_ASSERT_TRUE(should_send_refresh_config(true, 3, 12000, at));
  TEST_ASSERT_FALSE(should_send_refresh_config(false, 3, 12000, at));
  TEST_ASSERT_FALSE(should_send_refresh_config(true, -1, 12000, at));
  const std::uint32_t wrap = refresh_config_send_at(0xffffff00u);
  TEST_ASSERT_EQUAL_UINT32(0x4dcu, wrap);
  TEST_ASSERT_FALSE(should_send_refresh_config(true, 3, 0xffffffffu, wrap));
  TEST_ASSERT_TRUE(should_send_refresh_config(true, 3, 0x4dcu, wrap));
}

// While the answer waits the UDP frames stay in the socket, like the CLU receive task in _time_delay; afterwards they
// are read again.
void test_refresh_config_holds_udp_receive()
{
  TEST_ASSERT_TRUE(udp_receive_held(true));
  TEST_ASSERT_FALSE(udp_receive_held(false));
}

// A req_set_clu_ip waiting for its bind holds the UDP frames like the CLU receive task blocked in
// ipcfg_bind_staticip; without it and without refresh_config they are read.
void test_set_clu_ip_bind_holds_udp_receive()
{
  TEST_ASSERT_TRUE(udp_receive_held(false, true));
  TEST_ASSERT_TRUE(udp_receive_held(true, true));
  TEST_ASSERT_FALSE(udp_receive_held(false, false));
}

// The TFTP retransmission timer shortens the delay (R28): its time when below the maximum, 1 ms when it ran out,
// nothing without a transaction.
void test_delay_tftp_timer_shortens()
{
  LoopDelayInput in;
  in.now = 1000;
  in.max_loop_ms = 100;
  TEST_ASSERT_EQUAL_UINT32(100, compute_loop_delay(in));
  in.tftp_left_ms = 40;
  TEST_ASSERT_EQUAL_UINT32(40, compute_loop_delay(in));
  in.tftp_left_ms = 0;
  TEST_ASSERT_EQUAL_UINT32(1, compute_loop_delay(in));
  in.tftp_left_ms = 100;
  TEST_ASSERT_EQUAL_UINT32(100, compute_loop_delay(in));
}

// The loop wakes for the answer: the remaining time when shorter than the maximum, 1 ms when it has passed.
void test_delay_refresh_config_shortens()
{
  LoopDelayInput in;
  in.now = 1000;
  in.max_loop_ms = 100;
  in.refresh_config_armed = true;
  in.refresh_config_send_at = 1040;
  TEST_ASSERT_EQUAL(40u, compute_loop_delay(in));
  in.refresh_config_send_at = 990;
  TEST_ASSERT_EQUAL(1u, compute_loop_delay(in));
  in.refresh_config_send_at = 2500;
  TEST_ASSERT_EQUAL(100u, compute_loop_delay(in));
  in.refresh_config_armed = false;
  in.refresh_config_send_at = 1040;
  TEST_ASSERT_EQUAL(100u, compute_loop_delay(in));
}

namespace
{

// Fake UDP queue of the drop tests: frames by kind, taken from the front.
struct FakeQueue
{
  char kinds[48] = {};
  unsigned head = 0;
  unsigned tail = 0;
  unsigned answered = 0;
};

// TakeQueued of the fake queue: drops the front frame.
bool take_fake(void *ctx)
{
  auto *q = static_cast<FakeQueue *>(ctx);
  if (q->head == q->tail)
  {
    return false;
  }
  ++q->head;
  return true;
}

} // namespace

// Z-585: a req queued behind req_reset is dropped by the reset (like the CLU reboot) and never answered; a req sent
// after the reset reply is answered.
void test_reset_drops_queued_req()
{
  FakeQueue q;
  for (const char k : {'R', 'q', 'q'})
  {
    q.kinds[q.tail++] = k;
  }
  // The receive loop: a reset drops the rest of the queue, a req is answered.
  auto pass = [&q]() {
    while (q.head != q.tail)
    {
      const char k = q.kinds[q.head++];
      if (k == 'R')
      {
        TEST_ASSERT_EQUAL_UINT(2, grenton::task_loop::drop_queued(&take_fake, &q, 32));
      }
      else
      {
        ++q.answered;
      }
    }
  };
  pass();
  TEST_ASSERT_EQUAL_UINT(0, q.answered);
  q.kinds[q.tail++] = 'q';
  pass();
  TEST_ASSERT_EQUAL_UINT(1, q.answered);
}

// Z-585: the drop stops at `max` (the rest is handled normally) and at an empty queue; no callback drops nothing.
void test_drop_queued_bound_and_empty()
{
  FakeQueue q;
  q.tail = 40;
  TEST_ASSERT_EQUAL_UINT(32, grenton::task_loop::drop_queued(&take_fake, &q, 32));
  TEST_ASSERT_EQUAL_UINT(8, q.tail - q.head);
  TEST_ASSERT_EQUAL_UINT(8, grenton::task_loop::drop_queued(&take_fake, &q, 32));
  TEST_ASSERT_EQUAL_UINT(0, grenton::task_loop::drop_queued(&take_fake, &q, 32));
  TEST_ASSERT_EQUAL_UINT(0, grenton::task_loop::drop_queued(nullptr, &q, 32));
}

// Z-104: the cause of the loop delay is the input that cut it last in the check order; Max when none was shorter;
// the module deadline is named by its source.
void test_loop_delay_cause()
{
  using grenton::task_loop::DelayCause;
  grenton::task_loop::LoopDelayInput in;
  in.now = 1000;
  in.max_loop_ms = 100;
  grenton::task_loop::LoopDelay d = grenton::task_loop::compute_loop_delay_cause(in);
  TEST_ASSERT_EQUAL_UINT32(100, d.ms);
  TEST_ASSERT_TRUE(d.cause == DelayCause::Max);
  in.discovery_armed = true;
  in.discovery_send_at = 1040;
  d = grenton::task_loop::compute_loop_delay_cause(in);
  TEST_ASSERT_EQUAL_UINT32(40, d.ms);
  TEST_ASSERT_TRUE(d.cause == DelayCause::Discovery);
  in.module_due_left_ms = 10;
  in.module_due_source = grenton::task_loop::ModuleDueSource::AoutRamp;
  d = grenton::task_loop::compute_loop_delay_cause(in);
  TEST_ASSERT_EQUAL_UINT32(10, d.ms);
  TEST_ASSERT_TRUE(d.cause == DelayCause::AoutRamp);
  in.module_due_source = grenton::task_loop::ModuleDueSource::GateModbus;
  TEST_ASSERT_TRUE(grenton::task_loop::compute_loop_delay_cause(in).cause == DelayCause::GateModbus);
  in.module_due_source = grenton::task_loop::ModuleDueSource::Outputs;
  TEST_ASSERT_TRUE(grenton::task_loop::compute_loop_delay_cause(in).cause == DelayCause::ModuleOutputs);
  in.tftp_left_ms = 0;
  d = grenton::task_loop::compute_loop_delay_cause(in);
  TEST_ASSERT_EQUAL_UINT32(1, d.ms);
  TEST_ASSERT_TRUE(d.cause == DelayCause::Tftp);
  TEST_ASSERT_EQUAL_UINT32(d.ms, grenton::task_loop::compute_loop_delay(in));
  in.tftp_left_ms = 10; // equal to the module deadline: not shorter, the module stays the cause
  TEST_ASSERT_TRUE(grenton::task_loop::compute_loop_delay_cause(in).cause == DelayCause::ModuleOutputs);
  TEST_ASSERT_EQUAL_STRING("refresh_config", grenton::task_loop::delay_cause_name(DelayCause::RefreshConfig));
  TEST_ASSERT_EQUAL_STRING("max", grenton::task_loop::delay_cause_name(DelayCause::Max));
  TEST_ASSERT_EQUAL_STRING("?", grenton::task_loop::delay_cause_name(DelayCause::Count));
}

// Z-104: the meter counts passes, causes, early wakes and skipped waits and the step times; a window is handed out
// once it is complete, then a new one starts empty; the top cause and the top step without the sleep.
void test_loop_meter_window()
{
  using grenton::task_loop::DelayCause;
  using grenton::task_loop::LoopStep;
  grenton::task_loop::LoopMeter m;
  grenton::task_loop::LoopReport r;
  TEST_ASSERT_FALSE(m.roll(1000, 10000, r));
  m.pass(DelayCause::Max, 100, 100, false);
  m.pass(DelayCause::AoutRamp, 10, 1, false);    // woke 9 ms early
  m.pass(DelayCause::AoutRamp, 10, 9, false);    // 1 ms short: not early
  m.pass(DelayCause::AoutRamp, 10, 0, true);     // wait skipped
  m.step(LoopStep::Drain, 500);
  m.step(LoopStep::LuaPanel, 700);
  m.step(LoopStep::Sleep, 900000);
  TEST_ASSERT_FALSE(m.roll(10999, 10000, r));
  TEST_ASSERT_FALSE(r.valid);
  TEST_ASSERT_TRUE(m.roll(11000, 10000, r));
  TEST_ASSERT_TRUE(r.valid);
  TEST_ASSERT_EQUAL_UINT32(10000, r.window_ms);
  TEST_ASSERT_EQUAL_UINT32(4, r.passes);
  TEST_ASSERT_EQUAL_UINT32(130, r.chosen_ms);
  TEST_ASSERT_EQUAL_UINT32(1, r.early_wakes);
  TEST_ASSERT_EQUAL_UINT32(1, r.more_waiting);
  TEST_ASSERT_EQUAL_UINT32(3, r.cause_passes[static_cast<int>(DelayCause::AoutRamp)]);
  TEST_ASSERT_TRUE(grenton::task_loop::top_cause(r) == DelayCause::AoutRamp);
  TEST_ASSERT_TRUE(grenton::task_loop::top_step(r) == LoopStep::LuaPanel);
  TEST_ASSERT_EQUAL_STRING("lua_panel", grenton::task_loop::loop_step_name(LoopStep::LuaPanel));
  TEST_ASSERT_EQUAL_STRING("sleep", grenton::task_loop::loop_step_name(LoopStep::Sleep));
  TEST_ASSERT_EQUAL_STRING("?", grenton::task_loop::loop_step_name(LoopStep::Count));
  // The next window starts empty; a saturated step time stays at the maximum.
  m.step(LoopStep::Drain, UINT32_MAX);
  m.step(LoopStep::Drain, 5);
  TEST_ASSERT_TRUE(m.roll(4294967295u, 10000, r));
  TEST_ASSERT_EQUAL_UINT32(0, r.passes);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, r.step_us[static_cast<int>(LoopStep::Drain)]);
  TEST_ASSERT_TRUE(grenton::task_loop::top_cause(r) == DelayCause::Max);
  // Across the wrap of the millisecond clock: 9999 is 10000 ms after 4294967295.
  TEST_ASSERT_FALSE(m.roll(9998, 10000, r));
  TEST_ASSERT_TRUE(m.roll(9999, 10000, r));
  TEST_ASSERT_EQUAL_UINT32(10000, r.window_ms);
}

// A3-03: only a failed Storage load keeps the file aside.
void test_storage_keep_bad_copy()
{
  TEST_ASSERT_FALSE(storage_keep_bad_copy(StorageLoad::NoFile));
  TEST_ASSERT_FALSE(storage_keep_bad_copy(StorageLoad::Loaded));
  TEST_ASSERT_TRUE(storage_keep_bad_copy(StorageLoad::Failed));
}

// A3-03: saves wait only while a failed load left the unreadable file in place.
void test_storage_save_allowed()
{
  TEST_ASSERT_TRUE(storage_save_allowed(false, false));
  TEST_ASSERT_TRUE(storage_save_allowed(false, true));
  TEST_ASSERT_TRUE(storage_save_allowed(true, true));
  TEST_ASSERT_FALSE(storage_save_allowed(true, false));
}

// A3-04: failures set the flag, a good flush clears it, a good restore keeps the previous value.
void test_object_settings_failed_after()
{
  TEST_ASSERT_TRUE(object_settings_failed_after(false, SettingsEvent::RestoreFailed));
  TEST_ASSERT_TRUE(object_settings_failed_after(false, SettingsEvent::FlushFailed));
  TEST_ASSERT_TRUE(object_settings_failed_after(true, SettingsEvent::FlushFailed));
  TEST_ASSERT_FALSE(object_settings_failed_after(true, SettingsEvent::FlushOk));
  TEST_ASSERT_FALSE(object_settings_failed_after(false, SettingsEvent::FlushOk));
  TEST_ASSERT_TRUE(object_settings_failed_after(true, SettingsEvent::RestoreOk));
  TEST_ASSERT_FALSE(object_settings_failed_after(false, SettingsEvent::RestoreOk));
}

// Operator release of blocked Storage saves (Z-874 A3-03): a kept copy or the overwrite choice lifts the block; a
// failed retry without overwrite keeps it.
void test_storage_blocked_after_release()
{
  TEST_ASSERT_TRUE(storage_blocked_after_release(false, false));
  TEST_ASSERT_FALSE(storage_blocked_after_release(true, false));
  TEST_ASSERT_FALSE(storage_blocked_after_release(false, true));
  TEST_ASSERT_FALSE(storage_blocked_after_release(true, true));
}

// A count below, at and above the 16-bit limit: no wrap to a small number (Z-899).
void test_saturate_count16_limits()
{
  using namespace grenton::task_loop;
  TEST_ASSERT_EQUAL_UINT16(65534, saturate_count16(65534));
  TEST_ASSERT_EQUAL_UINT16(65535, saturate_count16(65535));
  TEST_ASSERT_EQUAL_UINT16(65535, saturate_count16(65536));
  TEST_ASSERT_EQUAL_UINT16(65535, saturate_count16(70000));
}

// Every issue, the first that applies wins; a healthy running project has none (Z-893).
void test_ready_issue_order()
{
  using namespace grenton::task_loop;
  ReadyInput in;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::Off);
  in.enabled = true;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::NotRunning);
  in.running = true;
  in.emergency = true;
  in.project_key_set = true;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::Emergency);
  in.emergency = false;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::NoProject);
  in.loaded = true;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::NoUdp);
  in.udp = true;
  in.key_store_failed = true;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::KeyStore);
  in.key_store_failed = false;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::None);
}

// Nothing running in the factory phase is no fault without a failed load; a failed load is one in any phase.
void test_ready_no_project_by_phase()
{
  using namespace grenton::task_loop;
  ReadyInput in;
  in.enabled = true;
  in.running = true;
  in.udp = true;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::None);
  in.load_failed = true;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::NoProject);
  in.load_failed = false;
  in.project_key_set = true;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::NoProject);
}

// Awaiting the first project: no MAIN.LUA and no project key; either one present ends the state (A-130).
void test_awaiting_project_needs_no_file_and_no_key()
{
  using namespace grenton::task_loop;
  TEST_ASSERT_TRUE(awaiting_project(true, false));
  TEST_ASSERT_FALSE(awaiting_project(true, true));
  TEST_ASSERT_FALSE(awaiting_project(false, false));
  TEST_ASSERT_FALSE(awaiting_project(false, true));
}

// A stored BAD_M.LUA (a project set aside after a failed start) is no wait for a first project (A-130).
void test_awaiting_project_false_with_bad_main()
{
  using namespace grenton::task_loop;
  TEST_ASSERT_TRUE(no_project_files(false, false));
  TEST_ASSERT_FALSE(no_project_files(false, true));
  TEST_ASSERT_FALSE(no_project_files(true, false));
  TEST_ASSERT_FALSE(awaiting_project(no_project_files(false, true), false));
  TEST_ASSERT_TRUE(awaiting_project(no_project_files(false, false), false));
}

// The emergency script of a board awaiting its first project is no issue; the UDP check still applies (A-130).
void test_ready_awaiting_project_not_degraded()
{
  using namespace grenton::task_loop;
  ReadyInput in;
  in.enabled = true;
  in.running = true;
  in.emergency = true;
  in.loaded = true;
  in.load_failed = true;
  in.awaiting_project = true;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::NoUdp);
  in.udp = true;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::None);
  in.loaded = false;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::None);
  in.awaiting_project = false;
  TEST_ASSERT_TRUE(ready_issue(in) == ReadyIssue::Emergency);
}

// A Storage file that exists and did not open is Failed, not NoFile, whatever the consumer left (Z-891).
void test_storage_failed_read_is_failed_not_no_file()
{
  using namespace grenton::task_loop;
  TEST_ASSERT_TRUE(storage_load_outcome(StorageLoad::NoFile, true) == StorageLoad::Failed);
  TEST_ASSERT_TRUE(storage_load_outcome(StorageLoad::NoFile, false) == StorageLoad::NoFile);
  TEST_ASSERT_TRUE(storage_load_outcome(StorageLoad::Loaded, false) == StorageLoad::Loaded);
  TEST_ASSERT_TRUE(storage_load_outcome(StorageLoad::Failed, false) == StorageLoad::Failed);
  TEST_ASSERT_TRUE(storage_keep_bad_copy(storage_load_outcome(StorageLoad::NoFile, true)));
}

// A:\\SETTINGS.USR that was not read is not rewritten by a flush without its records (Z-891).
void test_object_settings_flush_waits_after_failed_read()
{
  using namespace grenton::task_loop;
  TEST_ASSERT_FALSE(object_settings_flush_allowed(true));
  TEST_ASSERT_TRUE(object_settings_flush_allowed(false));
}

// Runs every test of the task loop decisions.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_storage_blocked_after_release);
  RUN_TEST(test_operator_request_reload_value_one_is_not_forget);
  RUN_TEST(test_delay_max_when_nothing_pending);
  RUN_TEST(test_refresh_config_due_after_1500_ms);
  RUN_TEST(test_refresh_config_holds_udp_receive);
  RUN_TEST(test_delay_refresh_config_shortens);
  RUN_TEST(test_delay_module_deadline_shortens);
  RUN_TEST(test_delay_discovery_shortens);
  RUN_TEST(test_delay_discovery_past_returns_one);
  RUN_TEST(test_delay_discovery_at_limit);
  RUN_TEST(test_delay_refresh_modules_shortens);
  RUN_TEST(test_delay_refresh_modules_ignored_when_discovery_armed);
  RUN_TEST(test_delay_refresh_modules_zero_becomes_one);
  RUN_TEST(test_operator_forget_wins_over_reload);
  RUN_TEST(test_operator_only_forget);
  RUN_TEST(test_operator_only_reload);
  RUN_TEST(test_operator_none);
  RUN_TEST(test_send_discovery_ready);
  RUN_TEST(test_send_discovery_not_armed);
  RUN_TEST(test_send_discovery_socket_closed);
  RUN_TEST(test_send_discovery_time_not_reached);
  RUN_TEST(test_send_discovery_time_exact);
  RUN_TEST(test_send_refresh_modules_ready);
  RUN_TEST(test_send_refresh_modules_step_false);
  RUN_TEST(test_send_refresh_modules_socket_closed);
  RUN_TEST(test_log_lua_heap_first_time);
  RUN_TEST(test_log_lua_heap_already_seen);
  RUN_TEST(test_log_lua_heap_back_to_zero);
  RUN_TEST(test_log_lua_heap_increased);
  RUN_TEST(test_flag_rise_logs_once_while_set);
  RUN_TEST(test_flag_rise_rearmed_after_clear);
  RUN_TEST(test_flag_rise_never_set);
  RUN_TEST(test_count_rise_logs_each_new_occurrence_once);
  RUN_TEST(test_advance_lua_yes);
  RUN_TEST(test_advance_lua_no_vm);
  RUN_TEST(test_advance_lua_not_loaded);
  RUN_TEST(test_storage_snapshot_all_ok);
  RUN_TEST(test_storage_snapshot_files_not_ok);
  RUN_TEST(test_storage_snapshot_not_loaded);
  RUN_TEST(test_storage_snapshot_no_buffer);
  RUN_TEST(test_deliver_port_input_yes);
  RUN_TEST(test_deliver_port_input_no_vm);
  RUN_TEST(test_deliver_port_input_not_opened);
  RUN_TEST(test_request_accepted_running);
  RUN_TEST(test_request_refused_not_running);
  RUN_TEST(test_request_accepted_on_lock_timeout);
  RUN_TEST(test_drain_step_budget_boundary);
  RUN_TEST(test_drain_step_across_wrap);
  RUN_TEST(test_recv_step_results);
  RUN_TEST(test_pick_temp_file);
  RUN_TEST(test_reset_drops_queued_req);
  RUN_TEST(test_drop_queued_bound_and_empty);
  RUN_TEST(test_loop_delay_cause);
  RUN_TEST(test_loop_meter_window);
  RUN_TEST(test_publish_gate_first_pass_due);
  RUN_TEST(test_publish_gate_interval_boundary);
  RUN_TEST(test_publish_gate_event_restarts_interval);
  RUN_TEST(test_publish_gate_across_wrap);
  RUN_TEST(test_config_json_due);
  RUN_TEST(test_set_clu_ip_bind_holds_udp_receive);
  RUN_TEST(test_delay_tftp_timer_shortens);
  RUN_TEST(test_storage_keep_bad_copy);
  RUN_TEST(test_storage_save_allowed);
  RUN_TEST(test_object_settings_failed_after);
  RUN_TEST(test_saturate_count16_limits);
  RUN_TEST(test_ready_issue_order);
  RUN_TEST(test_ready_no_project_by_phase);
  RUN_TEST(test_awaiting_project_needs_no_file_and_no_key);
  RUN_TEST(test_ready_awaiting_project_not_degraded);
  RUN_TEST(test_awaiting_project_false_with_bad_main);
  RUN_TEST(test_storage_failed_read_is_failed_not_no_file);
  RUN_TEST(test_object_settings_flush_waits_after_failed_read);
  return UNITY_END();
}
