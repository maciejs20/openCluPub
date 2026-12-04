// cluplug task: host for the port-bridge plugins, Lane::Fast, and owner of the /plugins/ files.
// Core 0, priority cfg::kTaskCluPlug (6, above httpd, operator 2026-10-20, Z-770; long work at
// cfg::kCluPlugLongWorkPriority, plugins/host/long_work.h), period cfg::kCluPlugFastPeriodMs = 10 ms on the tick grid.
// Runs the ESP32 plugin and, on a board with the i2c_expander feature, the PCF857x plugin after it.  Every
// cfg::kPinSampleMs (10 ms, operator 2026-10-19 Z-752, 2026-10-20 Z-770) the pass samples every input pin of both
// plugins (pin clock below, late-pass tolerance cfg::kPinSampleLateTolerance); there is no sampler task of its own.
// docs/clu-plugins.md 4.1, 4.2
//
// Thread safety:
//   s_ready, s_shutdown_requested, s_hold_applied, s_lua_loaded, s_pin_missed, s_pin_last_late, s_pass_max_us,
//   s_clu_started, s_hwtest_running, s_hwtest_ended_ms – std::atomic (the cluplug task writes s_lua_loaded and the
//   sampler figures, HTTP handlers read them through lua_ready() and sampler_view(); the app loop writes
//   s_clu_started, the hwtest writes the s_hwtest_* pair; the cluplug task reads them)

#include "plugins/plugins.h"
#include "plugins/host/host_internal.h"
#include "plugins/host/long_work.h"
#include "plugins/registry.h"
#include "plugins/onewire/onewire_plugin.h"
#include "plugins/pcf857x/pcf857x_plugin.h"

#include <Arduino.h>
#include <esp_timer.h>

#include <atomic>
#include <cstring>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/cpu_load.h"
#include "core/flash_writes.h"
#include "core/log.h"
#include "core/mem_steps.h"
#include "core/supervisor.h"
#include "core/task_start.h"
#include "grenton/grenton.h"
#include "hwtest_model.h"
#include "late_context.h"
#include "pin_clock.h"
#include "status_hold.h"

namespace plugins
{
namespace
{

constexpr const char *kTag = "cluplug";

// Ready flag: true after builtin_esp32().init().
std::atomic<bool> s_ready{false};

// Shutdown request flag: set by shutdown() before deep sleep.
std::atomic<bool> s_shutdown_requested{false};

// Hold-applied flag: set after hold_for_sleep() completes.
std::atomic<bool> s_hold_applied{false};

// Lua-loaded flag: copied from grenton::status() every iteration by the cluplug task and read
// by any task through lua_ready().  A status read without the lock keeps the last value (Z-152).
std::atomic<bool> s_lua_loaded{false};
// Port-input overflow counter of the grenton snapshot, copied with the flag above; read by health().
std::atomic<uint32_t> s_input_overflow{0};
// Start failures (one flag per plugins::StartFault): written by the app loop and the cluplug task, read by any task.
// SRAM (fetch_or).
std::atomic<uint8_t> s_start_faults{0};
// Script loads since start from the grenton snapshot (cluplug task only; a status read without the lock keeps
// the last value).
uint32_t s_lua_loads = 0;
// Pin sample clock of the pass (cluplug task only) and, for the dashboard, its failed-gap count, the lateness of the
// last failed gap and the longest high-priority pass (store only, internal RAM).
PinReadClock s_pin_clock;
std::atomic<uint32_t> s_pin_missed{0};
std::atomic<uint32_t> s_pin_last_late{0};
std::atomic<uint32_t> s_pass_max_us{0};
// Longest high-priority pass so far, as own work of the pass (cluplug task only; published in s_pass_max_us), and the
// run-time counter clock it is measured with (Z-771).
uint32_t s_pass_max = 0;
PassCpuClock s_pass_cpu;
// The CLU emulation started (app loop, note_clu_started()): the start grace of the pin samples is over.  The failed
// gaps of the start and whether their summary was logged (cluplug task only).
std::atomic<bool> s_clu_started{false};
StartLate s_start_late;
bool s_start_late_logged = false;
// Hardware test window (note_hwtest()): written by the hwtest (httpd, app loop), read by the cluplug task.  The end
// time is 0 before the first run ended.
std::atomic<bool> s_hwtest_running{false};
std::atomic<uint32_t> s_hwtest_ended_ms{0};
// Warning state of the counted failed gaps (Z-1031): one warning per run of gaps.  cluplug task only.
LateReport s_late_report;

// Logs the context of a failed sample gap read at `now_ms` (Z-924): the flash write that ended within the gap, if any
// (flash_writes::last_write()), and the busiest core-0 task of the last CPU load window (cpu_load::snapshot(), "no cpu
// window" while the sampling is paused).  Only on a new failed gap, so the two snapshot reads (each a short bounded
// lock wait) never run on the regular pass.  Its own frame (noinline) keeps the snapshot copy off the task loop's
// frame.  cluplug task.
[[gnu::noinline]] void log_late_context(uint32_t now_ms, uint32_t late_ms)
{
  LateContext c;
  const char *writer = nullptr;
  uint32_t write_ms = 0;
  if (flash_writes::last_write(writer, write_ms) && write_in_gap(now_ms, late_ms, cfg::kPinSampleMs, write_ms))
  {
    c.writer = writer;
    c.write_ago_ms = now_ms - write_ms;
  }
  const cpu_load::Snapshot cpu = cpu_load::snapshot();
  if (cpu.valid && cpu.read_ok)
  {
    const int top = busiest_core0(cpu.tasks, cpu.task_count);
    c.task = top < 0 ? "" : cpu.tasks[top].name;
    c.task_permille = top < 0 ? 0 : cpu.tasks[top].permille;
    c.window_ms = cpu.window_ms;
  }
  char line[160];
  format_late_context(line, sizeof line, c);
  LOGW(kTag, "%s", line);
}

// True when the last flash write (flash_writes, espPlatform) falls into the late gap that ends at `now_ms` with
// lateness `late_ms`; logged at debug level with the writer.  cluplug task.
bool gap_from_flash_write(uint32_t now_ms, uint32_t late_ms)
{
  const char *writer = nullptr;
  uint32_t write_ms = 0;
  if (!flash_writes::last_write(writer, write_ms) || !write_in_gap(now_ms, late_ms, cfg::kPinSampleMs, write_ms))
  {
    return false;
  }
  LOGD(kTag, "pin sample %lu ms late during a flash write (%s), not counted", static_cast<unsigned long>(late_ms),
       writer);
  return true;
}

// True when the late gap at `now_ms` falls into the hardware test window (note_hwtest()); logged at debug level.
// cluplug task.
bool gap_from_hwtest(uint32_t now_ms, uint32_t late_ms)
{
  if (!hwtest_model::in_test_window(s_hwtest_running.load(std::memory_order_acquire),
                                    s_hwtest_ended_ms.load(std::memory_order_acquire), now_ms,
                                    cfg::kHwtestAfterEffectMs))
  {
    return false;
  }
  LOGD(kTag, "pin sample %lu ms late during the hardware test, not counted", static_cast<unsigned long>(late_ms));
  return true;
}

// Whether this pass samples the pins (pin clock).  A sample later than the tolerance is one failed gap (a gap with a
// flash write in it, Z-1019, or in the hardware test window, Z-1031, is expected and not counted): logged once per run
// of gaps (late_gap_logged(), cfg::kPinLateQuietMs) with its lateness and a second line with its context
// (log_late_context()), and the count is published.  Until the CLU emulation started (start grace, operator
// 2026-11-17) a failed gap is only summed (pin_gap_counts()) and the sum logged once as info when the start ends.
// cluplug task.
bool pin_sample_due(uint32_t now_ms)
{
  const uint32_t before = s_pin_clock.missed;
  const bool due = pin_read_due(s_pin_clock, now_ms, cfg::kPinSampleMs, cfg::kPinSampleLateTolerance);
  const bool clu_started = s_clu_started.load(std::memory_order_acquire);
  if (clu_started && !s_start_late_logged)
  {
    s_start_late_logged = true;
    if (s_start_late.gaps > 0)
    {
      LOGI(kTag, "pin samples late before the CLU start: %lu gap(s), worst %lu ms (not counted)",
           static_cast<unsigned long>(s_start_late.gaps), static_cast<unsigned long>(s_start_late.worst_ms));
    }
  }
  if (s_pin_clock.missed != before && !pin_gap_counts(s_start_late, clu_started, s_pin_clock.last_late_ms))
  {
    // A gap of the start: off the failed-gap count of the dashboard.
    s_pin_clock.missed = before;
  }
  if (s_pin_clock.missed != before && gap_from_flash_write(now_ms, s_pin_clock.last_late_ms))
  {
    // A flash write or erase in the gap (core dump erase, OTA, settings save) stops the cache on both cores: an
    // expected delay of an admin action, off the count and without a warning (Z-1019, op. 2026-12-02).
    s_pin_clock.missed = before;
  }
  if (s_pin_clock.missed != before && gap_from_hwtest(now_ms, s_pin_clock.last_late_ms))
  {
    // The hardware test reads the whole flash and verifies the app image: the cache stops on both cores of a plain
    // ESP32, an expected delay of an admin action, off the count and without a warning (Z-1031, op. 2026-12-04).
    s_pin_clock.missed = before;
  }
  if (s_pin_clock.missed != before)
  {
    if (late_gap_logged(s_late_report, now_ms, cfg::kPinLateQuietMs))
    {
      LOGW(kTag, "pin samples missed (cluplug late): read %lu ms after due, tolerance %u ms",
           static_cast<unsigned long>(s_pin_clock.last_late_ms),
           static_cast<unsigned>(cfg::kPinSampleLateTolerance * cfg::kPinSampleMs));
      log_late_context(now_ms, s_pin_clock.last_late_ms);
    }
    s_pin_last_late.store(s_pin_clock.last_late_ms, std::memory_order_relaxed);
    s_pin_missed.store(s_pin_clock.missed, std::memory_order_relaxed);
  }
  return due;
}

// Run-time counter of the calling task [us]: vTaskGetInfo() without the stack scan (pdFALSE) and without the state
// lookup (state given), so it costs a few field reads.  cluplug task.
uint32_t own_run_time_us()
{
  TaskStatus_t self;
  vTaskGetInfo(nullptr, &self, pdFALSE, eRunning);
  return self.ulRunTimeCounter;
}

// At the start of a pass: records the own work of the previous pass (Z-771) – the smaller of its wall time `wall_us`
// (start to delay call, longer by preemption) and its CPU time (growth of this task's run-time counter, longer by the
// interrupts at its wake-up) – when it is one high-priority pass (not long work at the low priority, not a span of
// two passes after a late one, pass_cpu_us), and publishes a new maximum.  `slept` = the previous pass ended blocked
// in its delay.  cluplug task.
void note_pass_time(bool slept, uint32_t wall_us)
{
  const bool long_work = host::take_long_work_in_pass();
  uint32_t cpu_us = 0;
  if (!pass_cpu_us(s_pass_cpu, own_run_time_us(), long_work, slept, cpu_us))
  {
    return;
  }
  const uint32_t next = pass_max_us(s_pass_max, pass_own_us(wall_us, cpu_us), false);
  if (next != s_pass_max)
  {
    s_pass_max = next;
    s_pass_max_us.store(next, std::memory_order_relaxed);
  }
}

// Applies an ESP32 configuration saved from the web page, if one waits.  Its own frame (noinline) keeps the
// configuration copy off the task loop's frame while the plugin polls.  cluplug task only.
[[gnu::noinline]] void apply_pending_esp32()
{
  Esp32Config pending;
  if (host::take_pending_esp32(pending))
  {
    // Pins set up again, outputs off: long work, below httpd (Z-770).
    const host::LongWorkGuard low;
    builtin_esp32().configure(pending);
  }
}

// Start part of the cluplug task: reads the board configuration and the plugin files (the 1-Wire file too, for its
// pin), initialises the ESP32 plugin and then the PCF857x plugin.  File reads and pin set-up are long work, so the
// whole start runs at the long-work priority (Z-770).  cluplug task.
void start_plugins()
{
  const host::LongWorkGuard low;
  std::uint32_t mark = mem_steps::begin();
  host::load_board_config();
  const Esp32Config esp32 = host::load_plugin_files();
  // The 1-Wire pin is known before the ESP32 plugin takes its pins (the bus pin is exclusive); no 1-Wire plugin
  // without the onewire feature (thin header, scripts/build/features.py).
  if constexpr (board::kFeatures.onewire)
  {
    onewire::load_config();
  }
  host::load_bus_files();
  host::init_file_writer();
  mem_steps::end("plugin files", kTag, mark);
  mark = mem_steps::begin();
  builtin_esp32().init(board_config_active(), esp32);
  mem_steps::end("esp32 plugin", kTag, mark);
  // Expanders after the ESP32 plugin: their conflict check sees its channels (docs/architektura.md G3 guard).
  if constexpr (board::kFeatures.i2c_expander)
  {
    mark = mem_steps::begin();
    pcf857x::init();
    mem_steps::end("pcf857x plugin", kTag, mark);
  }
}

// cluplug task body: reads the board configuration and the plugin files (the 1-Wire file too, for its
// pin), initialises the ESP32 plugin and then the PCF857x plugin (expanders, own I2C buses)
// with them (pins of board functions are free only in mode "gpio"; outputs off until
// Lua writes them, 4.6), then polls it every kCluPlugFastPeriodMs, applies a configuration saved from the
// web page and performs file writes handed over by HTTP handlers.  After a shutdown request it holds
// the outputs as they are and only feeds the supervisor.  The start parts are boot memory steps (mem_steps) and run
// at the long-work priority (file reads, plugin init; Z-770); the loop runs at cfg::kTaskCluPlug.priority.
void task_cluplug(void *)
{
  supervisor::register_task(supervisor::Task::CluPlug);
  LOGI(kTag, "cluplug task started");
  start_plugins();
  s_ready.store(true, std::memory_order_release);

  // The pass runs on the tick grid, so every pass samples the pins exactly one pin sample period apart.
  TickType_t last_wake = xTaskGetTickCount();
  // Whether the last pass ended blocked in its delay (its run-time counter is complete then) and its wall time from
  // its start to its delay call (Z-771).
  bool slept = true;
  uint32_t wall_us = 0;
  while (true)
  {
    const int64_t pass_start_us = esp_timer_get_time();
    supervisor::feed(supervisor::Task::CluPlug);

    // Handle shutdown request (deep sleep).  Only a board with deep sleep can request it; `if constexpr` keeps the
    // hold code out of every other image (Z-803, Z-933 U-02).
    if constexpr (board::kFeatures.deep_sleep)
    {
      if (s_shutdown_requested.load(std::memory_order_acquire))
      {
        // Keep the current output levels during deep sleep (4.6).
        builtin_esp32().hold_for_sleep();
        s_hold_applied.store(true, std::memory_order_release);
        // Remain in the loop until the system sleeps; do nothing else.
        while (true)
        {
          supervisor::feed(supervisor::Task::CluPlug);
          vTaskDelay(pdMS_TO_TICKS(cfg::kCluPlugFastPeriodMs));
        }
      }
    }

    supervisor::mark(supervisor::Task::CluPlug, supervisor::Stage::CluPluginPoll);
    // The previous pass ended at its delay: its CPU time is complete now when it blocked there.
    note_pass_time(slept, wall_us);
    const uint32_t now = static_cast<uint32_t>(millis());
    const bool pin_sample = pin_sample_due(now);

    // Synchronise Lua-loaded flag from the grenton snapshot.  A read that timed out on the status lock
    // is empty ("Lua not loaded"): the last values stay, or the plugin would see one false
    // Lua unload (Z-152).
    const grenton::Snapshot gst = grenton::status();
    const bool lua = status_hold::pick(gst.read_ok, gst.lua_loaded, s_lua_loaded.load(std::memory_order_relaxed));
    s_lua_loaded.store(lua, std::memory_order_relaxed);
    s_input_overflow.store(status_hold::pick(gst.read_ok, gst.port_input_overflow,
                                             s_input_overflow.load(std::memory_order_relaxed)),
                           std::memory_order_relaxed);

    // A configuration saved from the web page (changed outputs off, then the new modes, 4.6).
    apply_pending_esp32();

    // Poll the ESP32 plugin (inputs, output snapshot, Lua state and reloads).
    s_lua_loads = status_hold::pick(gst.read_ok, gst.lua_loads, s_lua_loads);
    builtin_esp32().poll(now, lua, s_lua_loads, pin_sample);
    // The expanders read the snapshot copy the ESP32 plugin just refreshed.
    if constexpr (board::kFeatures.i2c_expander)
    {
      pcf857x::poll(now, lua, s_lua_loads, pin_sample);
    }

    // A file write from the web UI, if one waits (own supervisor stage inside).
    host::service_file_write();

    // A pass that ran past its slot (file write, starved by higher priorities) runs the next one at once, without a
    // burst of catch-up passes: the grid restarts from now; the pin clock counts a gap beyond its tolerance.
    const TickType_t period = pdMS_TO_TICKS(cfg::kCluPlugFastPeriodMs);
    const TickType_t ticks = xTaskGetTickCount();
    if (ticks - last_wake > period)
    {
      last_wake = ticks - period;
    }
    wall_us = static_cast<uint32_t>(esp_timer_get_time() - pass_start_us);
    slept = xTaskDelayUntil(&last_wake, period) == pdTRUE;
  }
}

} // namespace

namespace host
{

// See host_internal.h.
void note_start_fault(StartFault f)
{
  s_start_faults.fetch_or(static_cast<uint8_t>(1u << static_cast<unsigned>(f)), std::memory_order_relaxed);
}

} // namespace host

// See plugins.h.
bool start_fault(StartFault f)
{
  return (s_start_faults.load(std::memory_order_relaxed) & (1u << static_cast<unsigned>(f))) != 0;
}

// --- Public API ---

// Creates the cluplug and cluio FreeRTOS tasks (each creation one boot memory step: stack and task block).  Called
// once from the app loop, before grenton::start().
void start()
{
  const cfg::TaskSpec &spec = cfg::kTaskCluPlug;
  std::uint32_t mark = mem_steps::begin();
  // Stack in PSRAM (cfg::kTaskCluPlug.psram_stack); task_start logs a failure with the memory figures.
  if (!task_start::start(spec, task_cluplug, nullptr, nullptr))
  {
    LOGE(kTag, "cluplug task create failed");
    host::note_start_fault(StartFault::CluPlugTask);
  }
  mem_steps::end("cluplug task", kTag, mark);
  mark = mem_steps::begin();
  host::start_cluio();
  mem_steps::end("cluio task", kTag, mark);
}

// Both plugin tasks finished their start.
bool started()
{
  return s_ready.load(std::memory_order_acquire) && host::cluio_started();
}

// End of the start grace of the pin samples.
void note_clu_started()
{
  s_clu_started.store(true, std::memory_order_release);
}

// See plugins.h: the end time first, so the cluplug task never sees "not running" without it.
void note_hwtest(bool running)
{
  if (!running)
  {
    const uint32_t now = millis();
    // 0 means "no run ended": a millis() of 0 is moved by 1 ms.
    s_hwtest_ended_ms.store(now != 0 ? now : 1, std::memory_order_release);
  }
  s_hwtest_running.store(running, std::memory_order_release);
}

// Requests the GPIO hold of the current output levels and waits until it is applied (at most
// cfg::kCluPlugShutdownWaitMs).
// Called by power_manager before esp_deep_sleep_start(); a no-op on a board without deep sleep, where nothing calls
// it at run time and the hold code is not built (Z-803).
void shutdown()
{
  if constexpr (!board::kFeatures.deep_sleep)
  {
    return;
  }
  if (!s_ready.load(std::memory_order_acquire))
  {
    return;
  }
  s_shutdown_requested.store(true, std::memory_order_release);
  const uint32_t start = static_cast<uint32_t>(millis());
  while (!s_hold_applied.load(std::memory_order_acquire))
  {
    if (static_cast<uint32_t>(millis()) - start > cfg::kCluPlugShutdownWaitMs)
    {
      LOGW(kTag, "shutdown timeout");
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(cfg::kCluPlugShutdownPollMs));
  }
}

// Returns the number of channels provided by the ESP32 plugin.
size_t channel_count()
{
  return builtin_esp32().channel_count();
}

// Fills ChannelView for the channel at `index`.  Returns false if out of range.
bool channel_at(size_t index, ChannelView &out)
{
  return builtin_esp32().channel_at(index, out);
}

// Returns true when Lua scripts are loaded (the outputs follow the DOUT ports).
bool lua_ready()
{
  return s_lua_loaded.load(std::memory_order_relaxed);
}

// Number of pin channels in use (backlight not counted).
size_t channel_enabled_count()
{
  size_t n = 0;
  for (size_t i = 0; i < builtin_esp32().pin_channel_count(); ++i)
  {
    ChannelView view;
    if (builtin_esp32().channel_at(i, view) && view.enabled)
    {
      ++n;
    }
  }
  return n;
}

// Configured pin channels whose pin the active board modes do not allow.
size_t unavailable_channel_count()
{
  size_t n = 0;
  for (size_t i = 0; i < builtin_esp32().pin_channel_count(); ++i)
  {
    ChannelView view;
    if (builtin_esp32().channel_at(i, view) && view.mode != 0 && !view.available)
    {
      ++n;
    }
  }
  return n;
}

// Binding irregularities of the ESP32 plugin.
size_t binding_issue_count()
{
  return builtin_esp32().binding_issue_count();
}

// Pin sample period, tolerance, failed gaps, lateness of the last one and the longest high-priority pass.
SamplerView sampler_view()
{
  return SamplerView{cfg::kPinSampleMs, static_cast<uint16_t>(cfg::kPinSampleLateTolerance * cfg::kPinSampleMs),
                     s_pin_missed.load(std::memory_order_relaxed), s_pin_last_late.load(std::memory_order_relaxed),
                     s_pass_max_us.load(std::memory_order_relaxed)};
}

// One binding irregularity of the ESP32 plugin.
bool binding_issue_at(size_t index, BindingIssueView &out)
{
  return builtin_esp32().binding_issue_at(index, out);
}

// Pin channels whose view reports adc_error (read from the published view; the backlight has no ADC).
size_t adc_error_channel_count()
{
  size_t n = 0;
  for (size_t i = 0; i < builtin_esp32().pin_channel_count(); ++i)
  {
    ChannelView view; // fresh per channel: a view does not clear every field it does not fill
    if (builtin_esp32().channel_at(i, view) && view.enabled && view.adc_error)
    {
      ++n;
    }
  }
  return n;
}

// Gathers the counters of the host, the plugin files and the port bridge and decides the health
// with lib/plugins/plugins_model (plugin_health()).  Any task: every source is a copy or an atomic.
PluginHealth health()
{
  PluginHealthInput in;
  in.esp32_config = esp32_config_state();
  in.file_issues = static_cast<uint16_t>(plugin_file_issue_count());
  in.unavailable = static_cast<uint16_t>(unavailable_channel_count());
  in.binding_issues = static_cast<uint16_t>(binding_issue_count());
  in.input_overflow = s_input_overflow.load(std::memory_order_relaxed);
  in.adc_errors = static_cast<uint16_t>(adc_error_channel_count());
  if constexpr (board::kFeatures.i2c_expander)
  {
    in.expander_faults = static_cast<uint16_t>(expander_fault_count());
    in.binding_issues = static_cast<uint16_t>(in.binding_issues + expander_binding_issue_count());
  }
  return plugin_health(in);
}

// Enqueues a port-input event to the grenton task via grenton::post_port_input().
// Called by esp32_plugin::poll() through the edge-merge step.  edge_count travels with the
// event (the DIN logic does not use it, the CLU has no edge counter, Z-21).  Returns false when the queue is full.
bool deliver_input(uint32_t sn, uint8_t port_index, bool value, uint8_t edge_count)
{
  grenton::PortInputEvent ev;
  ev.sn = sn;
  ev.port_index = port_index;
  ev.value = value;
  ev.edge_count = edge_count;
  return grenton::post_port_input(ev);
}

} // namespace plugins
