#pragma once

// Pass helpers of the cluplug task.  Pin sample clock (operator 2026-10-19, Z-752; 10 ms and the late-pass tolerance
// operator 2026-10-20, Z-770): every input pin (ESP32 channels, expander ports) is sampled on the cluplug pass every
// pin sample period (board limit pin_sample_ms, 10 ms), not by a task of its own.  A late pass takes the sample at
// once; a pass later than the tolerance (a number of periods past the due sample) is a failed sample gap, counted for
// the dashboard irregularity.  The pass time and the binding check decision of the plugins (Z-771) are here too.
//
// Pure logic: the caller (cluplug task) owns the clock; not thread-safe.

#include <cstdint>

namespace plugins
{

// Time of the next sample, whether the first sample happened, the sample gaps beyond the tolerance since start and
// how late (ms past the due sample) the last such gap was read.
struct PinReadClock
{
  bool started = false;
  uint32_t next_ms = 0;
  uint32_t missed = 0;
  uint32_t last_late_ms = 0;
};

// True when the pass at `now_ms` samples the pins with the period `period_ms`: the first call, or the next sample time
// reached.  A sample late by less than a period keeps the grid (next time one period on); one late by a period or
// more starts the grid again from `now_ms` (no burst of samples).  A sample late by more than `tolerance` periods
// (operator 2026-10-20: 3, so at most 40 ms between two reads at 10 ms) adds 1 to `missed` and stores its lateness in
// `last_late_ms`; up to the tolerance nothing is counted.  `period_ms` 0 samples on every call and misses nothing.
bool pin_read_due(PinReadClock &clock, uint32_t now_ms, uint8_t period_ms, uint8_t tolerance);

// Failed sample gaps of the start (operator 2026-11-17): until the CLU emulation is started (it starts after the
// network, so the Wi-Fi association falls here) a failed gap is not counted for the dashboard nor logged as a warning;
// it only adds to this summary, logged once as an info line when the start ends.
struct StartLate
{
  uint32_t gaps = 0;
  uint32_t worst_ms = 0;
};

// Whether the failed gap read `late_ms` past the due sample counts as an irregularity: true once `clu_started`.
// Before that it adds 1 to `start.gaps`, raises `start.worst_ms` and returns false.
bool pin_gap_counts(StartLate &start, bool clu_started, uint32_t late_ms);

// Warning state of the failed sample gaps (Z-1031, esp32-cpp.md Logging): the first counted gap of a run of gaps is
// logged, the next ones only counted, until no gap was counted for the quiet time; then the next gap is logged again.
struct LateReport
{
  bool reported = false;
  uint32_t last_gap_ms = 0;
};

// Whether the counted failed gap at `now_ms` is logged: true when none is reported, or the last counted gap is
// `quiet_ms` or more ago (the stall recovered); records the gap either way.
bool late_gap_logged(LateReport &report, uint32_t now_ms, uint32_t quiet_ms);

// Longest high-priority cluplug pass so far: `max_us` raised to `pass_us` unless the pass ran long work at the low
// priority (`long_work`; its time includes the higher-priority tasks that ran meanwhile, Z-770).
uint32_t pass_max_us(uint32_t max_us, uint32_t pass_us, bool long_work);

// Run-time counter of the cluplug task (FreeRTOS, microseconds, wraps at 2^32) read at the start of the last pass.
// The kernel adds a task's run time to its counter when the task is switched out, so the growth between the starts
// of two passes is the CPU time of the first pass alone (Z-771): the time of a higher-priority task that preempted
// it and the time it waited blocked (I2C, a lock) are not in it.  That holds when the pass and the one before it
// both ended blocked in their delay: a pass that ends late (its next slot already due) does not block, so the time
// since its last switch-out moves into the next growth, which then spans parts of two passes and is not counted
// (such late passes are what the pin clock reports).
struct PassCpuClock
{
  bool started = false;
  uint32_t last = 0;
  bool prev_slept = true; // the pass before the previous one ended blocked
};

// At the start of a pass: stores `counter` and gives in `cpu_us` the counter growth since the last call (across its
// wrap).  `long_work` = the previous pass ran long work at the low priority, `slept` = it ended blocked in its delay.
// Returns true when `cpu_us` is the CPU time of one high-priority pass: not on the first call, not for a long-work
// pass and not when the growth spans two passes (the previous pass or the one before it did not block).
bool pass_cpu_us(PassCpuClock &clock, uint32_t counter, bool long_work, bool slept, uint32_t &cpu_us);

// Own work of one pass [us] (Z-771): the smaller of its wall time from its start to its delay call (`wall_us`, longer
// by every preemption) and its CPU time (`cpu_us`, longer by the interrupts that ran when the task was switched in at
// its wake-up, which the kernel adds to the task it switched to).
uint32_t pass_own_us(uint32_t wall_us, uint32_t cpu_us);

// Whether a plugin checks its bindings again after a snapshot copy (Z-771): only when the binding sequence `seq` is
// not the one of its last check (`checked`, updated).  A copy after a DOUT value change keeps every binding, so it
// costs no check; a plugin forces the next check by setting `checked` to a value no sequence has yet (its own
// configuration changed).
// `seq` kTargetsUnknown is always stale and leaves `checked` unknown, so the next copy is checked again too.
bool bindings_stale(uint32_t &checked, uint32_t seq);

// Binding sequence of a snapshot copy whose layout is not known for sure (Z-863 A4-04).
inline constexpr uint32_t kTargetsUnknown = 0xFFFFFFFFu;

// Binding sequence that belongs to a snapshot copy (Z-863 A4-04): `before` / `after` are the binding sequence read
// just before and just after the copy.  Equal: no rebuild finished in between, the copy has layout `after`.  Different:
// a rebuild raced the copy, the copy may be the old or the new layout, so kTargetsUnknown (check now and next time).
uint32_t copy_targets_seq(uint32_t before, uint32_t after);

} // namespace plugins
