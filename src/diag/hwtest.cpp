// Full hardware test (Z-1016): the hardware side of the steps planned by lib/diag/diag_hwtest.  The job state is
// shared under a mutex (written by request() on httpd and by step() on the app loop, read by to_json() on httpd); the
// work state (memory blocks, flash buffer, read position) belongs to the app loop alone.  Texts for the page are
// Polish.

#include "diag/hwtest.h"

#include <Arduino.h>
#include <esp_flash.h>
#include <esp_heap_caps.h>
#include <esp_image_format.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_psram.h>

#include <atomic>
#include <cstdio>
#include <new>

#include "hwtest_model.h"
#include "selftest_plan.h"

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/bsp.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "grenton/grenton.h"
#include "net/net.h"
#include "plugins/plugins.h"

namespace hwtest
{

namespace
{

using hwtest_model::Job;
using hwtest_model::Step;
using hwtest_model::Verdict;

constexpr const char *kTag = "hwtest";
// Lock wait of the job state: every holder only copies or writes a few fields.
constexpr TickType_t kLockWait = pdMS_TO_TICKS(50);

// Memory blocks held by a memory step and its counters (app loop only).
struct Work
{
  void *blocks[cfg::kHwtestMaxBlocks];
  std::size_t block_count;
  std::size_t tested;      // bytes tested by the current step
  std::size_t errors;      // words or reads with an error in the current step
  std::uint32_t flash_pos; // next flash address to read
  std::uint8_t *buf;       // flash read buffer (internal RAM, one sector)
  std::uint32_t pause_since;
  bool pause_asked;
};

// Job and work in one allocation, made at the first request and kept for the result.
struct State
{
  Job job;
  Work work;
};

// Written once by request() (httpd) before s_state is published; read by every function afterwards.
SemaphoreHandle_t s_mu = nullptr;
// Published by request() (httpd), read by step() (app loop) and to_json() (httpd).
std::atomic<State *> s_state{nullptr};
// Set by request() for a new run, taken by step() to reset the work state (app loop).
std::atomic<bool> s_new_run{false};
// Run in progress: set by request() (httpd), cleared by end_run() (app loop); read by in_window() (any task).
std::atomic<bool> s_running{false};
// millis() at the end of the last run, 0 before the first (written by end_run(), app loop; read by any task).
std::atomic<std::uint32_t> s_ended_ms{0};
// Set by step_internal() (app loop) once it took memory; read by min_free_lowered() (any task).
std::atomic<bool> s_min_lowered{false};

// Board parts of the plan (runtime bus state, compile-time features).
hwtest_model::Features features()
{
  constexpr selftest_plan::Plan kPlan = selftest_plan::plan(board::kFeatures, board::kVariant.psram_bytes,
                                                            board::kSpec.netifs, board::kSpec.netif_count);
  const bsp::Status b = bsp::status();
  return {kPlan.psram, b.has_i2c, b.has_rtc, kPlan.ethernet, board::kFeatures.onewire};
}

// Records the result of the current step (app loop).
void finish(Verdict v, const char *detail)
{
  State *st = s_state.load();
  rtos::MutexLock lock(s_mu, kLockWait);
  if (lock.locked())
  {
    hwtest_model::finish_step(st->job, v, detail, millis());
  }
}

// Sets the progress units of the current step (app loop).
void set_units(std::uint32_t done, std::uint32_t total)
{
  State *st = s_state.load();
  rtos::MutexLock lock(s_mu, kLockWait);
  if (lock.locked())
  {
    st->job.done = done;
    st->job.total = total;
  }
}

// Frees every block the memory step holds.
void free_blocks(Work &w)
{
  for (std::size_t i = 0; i < w.block_count; ++i)
  {
    heap_caps_free(w.blocks[i]);
  }
  w.block_count = 0;
}

// Writes and checks every pattern on `bytes` at `p`; returns the words with an error.
std::size_t test_block(void *p, std::size_t bytes)
{
  auto *words = static_cast<std::uint32_t *>(p);
  const auto base = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p));
  std::size_t errors = 0;
  for (std::uint8_t k = 0; k < hwtest_model::kPatternCount; ++k)
  {
    const auto pat = static_cast<hwtest_model::Pattern>(k);
    hwtest_model::fill(words, bytes / 4, pat, base);
    errors += hwtest_model::count_errors(words, bytes / 4, pat, base);
  }
  return errors;
}

// Takes and tests memory blocks of `caps` until the slice ends; true when the heap is used up (or the block list is
// full), so the step can end.
bool memory_slice(Work &w, std::uint32_t caps, std::size_t reserve, std::size_t max_chunk, std::uint32_t until)
{
  while (static_cast<std::int32_t>(until - millis()) > 0)
  {
    const std::size_t free_b = heap_caps_get_free_size(caps);
    const std::size_t largest = heap_caps_get_largest_free_block(caps);
    const std::size_t n = hwtest_model::next_chunk(free_b, largest, reserve, max_chunk, cfg::kHwtestMinChunkBytes);
    void *p = (n == 0 || w.block_count >= cfg::kHwtestMaxBlocks) ? nullptr : heap_caps_malloc(n, caps);
    if (p == nullptr)
    {
      return true;
    }
    w.blocks[w.block_count++] = p;
    w.errors += test_block(p, n);
    w.tested += n;
  }
  return false;
}

// Internal RAM step: blocks down to cfg::kHwtestInternalReserveBytes free; marks the SDK minimum as lowered by the
// test (min_free_lowered()).
void step_internal(Work &w, std::uint32_t until)
{
  constexpr std::uint32_t kCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  s_min_lowered.store(true);
  if (!memory_slice(w, kCaps, cfg::kHwtestInternalReserveBytes, cfg::kHwtestInternalChunkBytes, until))
  {
    set_units(w.block_count, cfg::kHwtestMaxBlocks);
    return;
  }
  free_blocks(w);
  char d[hwtest_model::kDetailCap];
  std::snprintf(d, sizeof d, "przetestowano %u KB, błędy: %u", static_cast<unsigned>(w.tested / 1024),
                static_cast<unsigned>(w.errors));
  finish(hwtest_model::count_verdict(w.tested, w.errors), d);
}

// PSRAM step: blocks down to cfg::kHwtestPsramReserveBytes free, then the chip size against the variant.
void step_psram(Work &w, std::uint32_t until)
{
  if (!memory_slice(w, psram::kCaps, cfg::kHwtestPsramReserveBytes,
                    cfg::kHwtestPsramChunkBytes, until))
  {
    set_units(w.block_count, cfg::kHwtestMaxBlocks);
    return;
  }
  free_blocks(w);
  const std::size_t chip = esp_psram_is_initialized() ? esp_psram_get_size() : 0;
  char d[hwtest_model::kDetailCap];
  std::snprintf(d, sizeof d, "układ %u/%u KB, test %u KB, błędy: %u",
                static_cast<unsigned>(chip / 1024), static_cast<unsigned>(board::kVariant.psram_bytes / 1024),
                static_cast<unsigned>(w.tested / 1024), static_cast<unsigned>(w.errors));
  finish(hwtest_model::psram_verdict(chip, board::kVariant.psram_bytes, w.tested, w.errors), d);
}

// Flash step: reads the whole chip sector by sector until the slice ends.
void step_flash(Work &w, std::uint32_t until)
{
  std::uint32_t size = 0;
  if (w.buf == nullptr || esp_flash_get_size(nullptr, &size) != ESP_OK)
  {
    finish(Verdict::Fail, w.buf == nullptr ? "brak pamięci na bufor odczytu" : "odczyt rozmiaru nieudany");
    return;
  }
  while (w.flash_pos < size && static_cast<std::int32_t>(until - millis()) > 0)
  {
    if (esp_flash_read(nullptr, w.buf, w.flash_pos, cfg::kHwtestFlashChunkBytes) != ESP_OK)
    {
      ++w.errors;
    }
    w.flash_pos += cfg::kHwtestFlashChunkBytes;
    w.tested += cfg::kHwtestFlashChunkBytes;
  }
  set_units(w.flash_pos, size);
  if (w.flash_pos < size)
  {
    return;
  }
  char d[hwtest_model::kDetailCap];
  std::snprintf(d, sizeof d, "odczytano %u MB, błędy odczytu: %u", static_cast<unsigned>(size / (1024 * 1024)),
                static_cast<unsigned>(w.errors));
  finish(hwtest_model::count_verdict(w.tested, w.errors), d);
}

// App image step: verifies the running image (structure and SHA-256) with the ESP-IDF image check.
void step_app_image()
{
  const esp_partition_t *running = esp_ota_get_running_partition();
  if (running == nullptr)
  {
    finish(Verdict::Fail, "brak uruchomionej partycji");
    return;
  }
  const esp_partition_pos_t pos{running->address, running->size};
  esp_image_metadata_t meta{};
  const std::uint32_t verify_start = millis();
  const esp_err_t err = esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &meta);
  // The duration on each board is not measured yet (Z-1030): logged once per test run.
  LOGI(kTag, "app image verify %u ms", static_cast<unsigned>(millis() - verify_start));
  char d[hwtest_model::kDetailCap];
  if (err != ESP_OK)
  {
    LOGW(kTag, "app image %s: %s", running->label, esp_err_to_name(err));
    std::snprintf(d, sizeof d, "obraz %s uszkodzony (%s)", running->label, esp_err_to_name(err));
    finish(Verdict::Fail, d);
    return;
  }
  std::snprintf(d, sizeof d, "obraz %s poprawny, %u KB", running->label, static_cast<unsigned>(meta.image_len / 1024));
  finish(Verdict::Pass, d);
}

// Partition step: every partition lies inside the chip and its first sector reads without error.
void step_partitions(Work &w)
{
  std::uint32_t size = 0;
  if (w.buf == nullptr || esp_flash_get_size(nullptr, &size) != ESP_OK)
  {
    finish(Verdict::Fail, "odczyt nieudany");
    return;
  }
  unsigned count = 0;
  unsigned bad = 0;
  esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
  for (; it != nullptr; it = esp_partition_next(it))
  {
    const esp_partition_t *p = esp_partition_get(it);
    const std::size_t n = p->size < cfg::kHwtestFlashChunkBytes ? p->size : cfg::kHwtestFlashChunkBytes;
    ++count;
    if (p->address + p->size > size || esp_partition_read(p, 0, w.buf, n) != ESP_OK)
    {
      LOGW(kTag, "partition %s unreadable", p->label);
      ++bad;
    }
  }
  esp_partition_iterator_release(it);
  char d[hwtest_model::kDetailCap];
  std::snprintf(d, sizeof d, "partycji: %u, nieczytelnych: %u", count, bad);
  finish((count == 0 || bad != 0) ? Verdict::Fail : Verdict::Pass, d);
}

// I2C step: a fresh scan of the board bus (this is the app loop, the scan's owner) and the answering addresses.
void step_i2c()
{
  bsp::request_i2c_scan();
  bsp::tick_i2c_scan();
  const bsp::I2cScanSnapshot snap = bsp::i2c_scan_snapshot();
  unsigned found = 0;
  for (const std::uint8_t byte : snap.found)
  {
    found += static_cast<unsigned>(__builtin_popcount(byte));
  }
  char d[hwtest_model::kDetailCap];
  std::snprintf(d, sizeof d, snap.complete ? "odpowiada urządzeń: %u" : "skan przerwany błędem magistrali (%u)",
                found);
  finish(hwtest_model::i2c_verdict(snap.complete, found), d);
}

// RTC step: the chip answered at its last access and holds a valid time.
void step_rtc()
{
  const bsp::Status b = bsp::status();
  const Verdict v = hwtest_model::rtc_verdict(b.rtc, b.rtc_time_valid);
  const char *text = v == Verdict::Pass ? "czas ważny" : "brak ważnego czasu";
  finish(v, v == Verdict::Fail ? "układ RTC nie odpowiada" : text);
}

// Ethernet PHY step: its registers read (BMCR and BMSR shown).
void step_eth_phy()
{
  std::uint16_t regs[net::kPhyRegCount] = {};
  if (!net::phy_registers(regs))
  {
    finish(Verdict::Fail, "rejestry PHY nieczytelne");
    return;
  }
  char d[hwtest_model::kDetailCap];
  std::snprintf(d, sizeof d, "rejestry PHY odczytane, BMCR 0x%04X, BMSR 0x%04X", static_cast<unsigned>(regs[0]),
                static_cast<unsigned>(regs[1]));
  finish(Verdict::Pass, d);
}

// 1-Wire step: the last reset and presence result of every enabled bus (the cluio task owns the buses).
void step_onewire()
{
  if constexpr (board::kFeatures.onewire)
  {
    const plugins::OneWireStatus o = plugins::onewire_status();
    std::uint8_t ok = 0;
    for (std::uint8_t i = 0; i < o.bus_count; ++i)
    {
      ok += o.buses[i].state == onewire_model::BusState::Ok ? 1 : 0;
    }
    const std::uint8_t enabled = o.enabled ? o.bus_count : 0;
    char d[hwtest_model::kDetailCap];
    const char *fmt = enabled == 0 ? "1-Wire wyłączone w ustawieniach" : "magistrale z obecnością: %u z %u";
    std::snprintf(d, sizeof d, fmt, static_cast<unsigned>(ok), static_cast<unsigned>(enabled));
    finish(hwtest_model::onewire_verdict(enabled, ok), d);
  }
}

// CLU pause step: asks the grenton task to pause and waits (up to cfg::kHwtestPauseWaitMs) until it stands; a board
// without the CLU emulation skips it.
void step_pause(Work &w)
{
  State *st = s_state.load();
  bool stands = true;
  // The grenton calls are not linked without the CLU emulation, as in end_run().
  if constexpr (board::kFeatures.clu)
  {
    if (!w.pause_asked)
    {
      grenton::set_paused(true);
      w.pause_asked = true;
      w.pause_since = millis();
    }
    stands = grenton::paused();
  }
  if (stands)
  {
    rtos::MutexLock lock(s_mu, kLockWait);
    if (lock.locked())
    {
      hwtest_model::skip_step(st->job, millis());
    }
    return;
  }
  if (millis() - w.pause_since >= cfg::kHwtestPauseWaitMs)
  {
    finish(Verdict::Fail, "emulacja CLU nie zatrzymała się");
  }
}

// Runs the slice of the current step until `until`.
void run_step(Work &w, Step s, std::uint32_t until)
{
  switch (s)
  {
  case Step::CluPause:
    step_pause(w);
    break;
  case Step::InternalRam:
    step_internal(w, until);
    break;
  case Step::Psram:
    step_psram(w, until);
    break;
  case Step::Flash:
    step_flash(w, until);
    break;
  case Step::AppImage:
    step_app_image();
    break;
  case Step::Partitions:
    step_partitions(w);
    break;
  case Step::I2c:
    step_i2c();
    break;
  case Step::Rtc:
    step_rtc();
    break;
  case Step::EthPhy:
    step_eth_phy();
    break;
  case Step::OneWire:
    step_onewire();
    break;
  }
}

// Clears the work state for a new run and takes the flash buffer (internal RAM: flash reads stop the cache).
void reset_work(Work &w)
{
  free_blocks(w);
  heap_caps_free(w.buf);
  w = Work{};
  constexpr std::uint32_t kInternal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  w.buf = static_cast<std::uint8_t *>(heap_caps_malloc(cfg::kHwtestFlashChunkBytes, kInternal));
}

// Ends a run: frees the buffer, resumes the CLU emulation, ends the test window (in_window(), the plugins' late-gap
// classification) and logs the verdict.
void end_run(Work &w, const Job &job)
{
  free_blocks(w);
  heap_caps_free(w.buf);
  w.buf = nullptr;
  if constexpr (board::kFeatures.clu)
  {
    // An image without the CLU emulation (tfbus class) links neither the grenton module nor the plugin host (G3).
    grenton::set_paused(false);
    plugins::note_hwtest(false);
  }
  const std::uint32_t now = millis();
  // 0 means "no run ended": a millis() of 0 is moved by 1 ms.
  s_ended_ms.store(now != 0 ? now : 1);
  s_running.store(false);
  LOGI(kTag, "done: %s in %lu ms", hwtest_model::verdict_name(job.overall),
       static_cast<unsigned long>(job.duration_ms));
}

// Reads the running state and the current step under the lock; false when no run is active or the lock is busy.
bool current_step(State *st, Step &out)
{
  rtos::MutexLock lock(s_mu, kLockWait);
  if (!lock.locked() || st->job.state != hwtest_model::State::Running)
  {
    return false;
  }
  out = hwtest_model::current(st->job);
  return true;
}

} // namespace

// See hwtest.h.
bool request(bool &no_memory)
{
  no_memory = false;
  if (s_state.load() == nullptr)
  {
    s_mu = xSemaphoreCreateMutex();
    void *mem = psram::allocate(sizeof(State));
    if (s_mu == nullptr || mem == nullptr)
    {
      no_memory = true;
      psram::release(mem);
      if (s_mu != nullptr)
      {
        vSemaphoreDelete(s_mu);
        s_mu = nullptr;
      }
      return false;
    }
    s_state.store(new (mem) State{});
  }
  State *st = s_state.load();
  rtos::MutexLock lock(s_mu, kLockWait);
  if (!lock.locked() || !hwtest_model::start(st->job, features(), millis()))
  {
    return false;
  }
  s_new_run.store(true);
  s_running.store(true);
  // The plugin host (pin samples) is linked only with the CLU emulation, as in end_run().
  if constexpr (board::kFeatures.clu)
  {
    plugins::note_hwtest(true);
  }
  LOGI(kTag, "started");
  return true;
}

// See hwtest.h.
void step()
{
  State *st = s_state.load();
  if (st == nullptr)
  {
    return;
  }
  if (s_new_run.exchange(false))
  {
    reset_work(st->work);
  }
  supervisor::mark(supervisor::Task::App, supervisor::Stage::HwTest);
  const std::uint32_t until = millis() + cfg::kHwtestSliceMs;
  Step s = Step::CluPause;
  bool ran = false;
  while (current_step(st, s) && static_cast<std::int32_t>(until - millis()) > 0)
  {
    run_step(st->work, s, until);
    ran = true;
    supervisor::feed(supervisor::Task::App);
    // The pause is only waited for: one look per app loop pass, never a busy wait.
    if (s == Step::CluPause)
    {
      break;
    }
  }
  if (ran && !current_step(st, s) && st->job.state == hwtest_model::State::Done)
  {
    end_run(st->work, st->job);
  }
}

// See hwtest.h.
bool to_json(JsonObject out)
{
  State *st = s_state.load();
  if (st == nullptr)
  {
    out["state"] = "idle";
    out["progress"] = 0;
    out["results"].to<JsonArray>();
    return true;
  }
  rtos::MutexLock lock(s_mu, kLockWait);
  if (!lock.locked())
  {
    return false;
  }
  const Job &job = st->job;
  out["state"] = hwtest_model::state_name(job.state);
  if (job.state == hwtest_model::State::Running)
  {
    out["step"] = hwtest_model::step_name(hwtest_model::current(job));
  }
  out["progress"] = hwtest_model::progress(job.index, job.steps.count, job.done, job.total);
  JsonArray arr = out["results"].to<JsonArray>();
  for (std::uint8_t i = 0; i < job.result_count; ++i)
  {
    JsonObject o = arr.add<JsonObject>();
    o["name"] = hwtest_model::step_name(job.results[i].step);
    o["status"] = hwtest_model::verdict_name(job.results[i].verdict);
    o["detail"] = static_cast<const char *>(job.results[i].detail);
  }
  if (job.state == hwtest_model::State::Done)
  {
    out["overall"] = hwtest_model::verdict_name(job.overall);
    out["duration_ms"] = job.duration_ms;
  }
  return true;
}

// See hwtest.h.
bool in_window(std::uint32_t now_ms)
{
  return hwtest_model::in_test_window(s_running.load(), s_ended_ms.load(), now_ms, cfg::kHwtestAfterEffectMs);
}

// See hwtest.h.
bool min_free_lowered()
{
  return s_min_lowered.load();
}

} // namespace hwtest
