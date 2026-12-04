// Board support entry point: brings the hardware up in the right order, keeps the combined
// status and owns the I2C scan result (run at start and on request from the web UI).

#include "bsp/bsp.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <sys/time.h>

#include <atomic>
#include <cstdio>
#include <ctime>

#include "bsp/ch422g/ch422g.h"
#include "bsp/display/display.h"
#include "bsp/gt911/gt911.h"
#include "bsp/i2c_bus.h"
#include "bsp/ds3231/ds3231.h"
#include "bsp/pcf85063/pcf85063.h"
#include "bsp/ssd1306/ssd1306.h"
#include "app/app_config.h"
#include "bsp/board.h"
#include "board_expander.h"
#include "core/log.h"
#include "core/rtos_lock.h"
#include "core_clock.h"
#include "i2c_addr_list.h"
#include "retry_gate.h"

namespace bsp
{

namespace
{
constexpr const char *kTag = "bsp";

// Result of the last I2C scan: private, accessed under the mutex.
I2cScanSnapshot s_scan;
StaticSemaphore_t s_scan_mu_buf;
SemaphoreHandle_t s_scan_mu = nullptr;
// Request for a new scan from the web UI (thread-safe).
std::atomic<bool> s_scan_requested{false};

Status s_status;
// Live touch and expander state (Status::touch, Status::expander): s_touch_ok written by init() and the app loop
// (tick_expander_retry() after a late CH422G start), s_touch_failed by the ui task (report_touch_failed()); read by
// status() from any task.  File statics in SRAM.
std::atomic<bool> s_touch_ok{false};
std::atomic<bool> s_touch_failed{false};
// App loop only: the touch start still waits for the CH422G (it failed in init()), and display was started.
bool s_touch_init_pending = false;
bool s_with_display = false;
// App loop only: one CH422G retry per cfg::kCh422gRetryMs.
retry_gate::RetryGate s_expander_retry(cfg::kCh422gRetryMs);
// Board RTC state (Status::rtc), written by init() and rtc_store_now() from any task; a change of the store result is
// logged once (s_rtc_last_store holds the last core_clock::StoreResult; it starts at None, so the first result of any
// kind, a failed write included, is logged).  File statics: SRAM, so the exchange() is safe on Xtensa.
std::atomic<bool> s_rtc_ok{false};
std::atomic<bool> s_rtc_time_valid{false};
// Fraction set with a restored RTC second: the middle of the second the chip reports (F7).
constexpr suseconds_t kRtcRestoreUsec = 500000;
std::atomic<uint8_t> s_rtc_last_store{static_cast<uint8_t>(core_clock::StoreResult::None)};

// Logs the scan result: the count and the full address list.  A list longer than one log line
// continues on "(cont.)" lines, so no address is cut off (Z-19).  Called from do_scan().
void log_scan(const I2cScanSnapshot &snap)
{
  const size_t count = board_model::count_i2c_addrs(snap.found, i2c_bus::kFirstDeviceAddr,
                                                     i2c_bus::kLastDeviceAddr);
  char buf[cfg::kI2cScanLogAddrChars + 1] = {};
  unsigned next = i2c_bus::kFirstDeviceAddr;
  board_model::format_i2c_addr_chunk(snap.found, next, i2c_bus::kLastDeviceAddr, buf, sizeof buf);
  LOGI(kTag, "i2c scan%s: %u device(s):%s", snap.complete ? "" : " (incomplete)", static_cast<unsigned>(count),
       count == 0 ? " none" : buf);
  while (next <= i2c_bus::kLastDeviceAddr)
  {
    if (board_model::format_i2c_addr_chunk(snap.found, next, i2c_bus::kLastDeviceAddr, buf, sizeof buf) == 0)
    {
      break; // no address left (or the buffer holds no item): nothing more to log
    }
    LOGI(kTag, "i2c scan (cont.):%s", buf);
  }
}

// Runs a scan and stores the result in the snapshot.  The mutex wait is bounded
// (cfg::kI2cScanLockWaitMs): if the web server holds it for too long the new result is dropped
// and the old one stays, instead of blocking the application loop under the task watchdog.
// Must be called after the mutex is created.
void do_scan()
{
  I2cScanSnapshot snap;
  snap.started_ms = static_cast<uint32_t>(millis());
  snap.complete = i2c_bus::scan(snap.found);
  snap.duration_ms = static_cast<uint32_t>(millis()) - snap.started_ms;
  log_scan(snap);

  rtos::MutexLock lock(s_scan_mu, pdMS_TO_TICKS(cfg::kI2cScanLockWaitMs));
  if (!lock.locked())
  {
    LOGW(kTag, "i2c scan result not stored: snapshot mutex busy");
    return;
  }
  snap.seq = s_scan.seq + 1;
  s_scan = snap;
}
// Writes the off level to every output expander of the board spec (board_model::output_off_writes: one port write of
// a PCF857x, the output and then the configuration register of a TCA9554, which has no reset line and keeps its
// outputs over a software restart until this runs); a write that fails is logged, the rest of that chip is skipped
// and left to the expander plugin, which reports it on the web page.  Runs in every class, also without the plugin.
// Called from init().
void outputs_off()
{
  for (uint8_t i = 0; i < board::kSpec.device_count; ++i)
  {
    const board_model::BoardDevice &d = board::kSpec.devices[i];
    board_model::PortWrite writes[board_model::kMaxPortWrites] = {};
    const uint8_t n = board_model::output_off_writes(d, writes);
    for (uint8_t w = 0; w < n; ++w)
    {
      const i2c_bus::Result r = i2c_bus::write(d.i2c_addr, writes[w].bytes, writes[w].len);
      if (r != i2c_bus::Result::Ok)
      {
        LOGW(kTag, "%s: outputs off at 0x%02X failed (%s)", d.id, d.i2c_addr, i2c_bus::result_name(r));
        break;
      }
    }
  }
}

// The board RTC chip of the spec: only its driver is built (scripts/build/features.py entries rtc_pcf85063 and
// rtc_ds3231, op. 2026-10-23), so each call below names a driver only in the branch of that chip; a board without an
// RTC (RtcChip::None) never calls them (the callers are under `if constexpr (board::kFeatures.rtc)`).
constexpr bool kRtcDs3231 = board::kSpec.rtc_chip == board_model::RtcChip::Ds3231;
constexpr bool kRtcPcf85063 = board::kSpec.rtc_chip == board_model::RtcChip::Pcf85063;
// Name of the board RTC chip in the logs.
constexpr const char *kRtcChipName = kRtcDs3231 ? "DS3231" : "PCF85063";

// Start check of the board RTC chip (ds3231::init() or pcf85063::init()); the bus result (NotReady without a chip).
// Init task.
i2c_bus::Result rtc_chip_init(bool &trusted)
{
  if constexpr (kRtcDs3231)
  {
    return ds3231::init(trusted);
  }
  else if constexpr (kRtcPcf85063)
  {
    return pcf85063::init(trusted);
  }
  else
  {
    trusted = false;
    return i2c_bus::Result::NotReady;
  }
}

// Time block read of the board RTC chip; the bus result, `epoch`/`valid` set (NotReady without a chip).  Init task.
i2c_bus::Result rtc_chip_read(int64_t &epoch, bool &valid)
{
  if constexpr (kRtcDs3231)
  {
    return ds3231::read(epoch, valid);
  }
  else if constexpr (kRtcPcf85063)
  {
    return pcf85063::read(epoch, valid);
  }
  else
  {
    epoch = 0;
    valid = false;
    return i2c_bus::Result::NotReady;
  }
}

// Time write of the board RTC chip; the bus result (NotReady without a chip).  Any task (rtc_store_now()).
i2c_bus::Result rtc_chip_write([[maybe_unused]] int64_t epoch)
{
  if constexpr (kRtcDs3231)
  {
    return ds3231::write(epoch);
  }
  else if constexpr (kRtcPcf85063)
  {
    return pcf85063::write(epoch);
  }
  else
  {
    return i2c_bus::Result::NotReady;
  }
}

// Logs the outcome of the start restore (core_clock::restore()): the time set, or why the clock stays unset.
void log_restore(const core_clock::RestoreResult &r)
{
  const char *bus = i2c_bus::result_name(static_cast<i2c_bus::Result>(r.bus));
  switch (r.outcome)
  {
  case core_clock::RestoreOutcome::Restored:
    LOGI(kTag, "rtc: system time set from the RTC: %lld (UTC)", static_cast<long long>(r.epoch));
    break;
  case core_clock::RestoreOutcome::BusDown:
    LOGW(kTag, "rtc: board I2C bus down, time not restored");
    break;
  case core_clock::RestoreOutcome::Control1Failed:
    LOGW(kTag, "rtc: %s control register check failed: %s", kRtcChipName, bus);
    break;
  case core_clock::RestoreOutcome::Untrusted:
    LOGW(kTag, "rtc: %s oscillator stopped, in test mode or in 12 h mode, time not restored and cleared", kRtcChipName);
    break;
  case core_clock::RestoreOutcome::ReadFailed:
    LOGW(kTag, "rtc: %s read failed: %s", kRtcChipName, bus);
    break;
  case core_clock::RestoreOutcome::Invalid:
    LOGW(kTag, "rtc: no valid time in the chip (oscillator stopped or out of range)");
    break;
  case core_clock::RestoreOutcome::SetFailed:
    LOGW(kTag, "rtc: settimeofday failed");
    break;
  }
}

// Logs a change of the RTC store result (core_clock::store_log_needed()); `bus` is the write result of Failed, `now`
// the system time of BelowBound.
void log_store(core_clock::StoreResult res, i2c_bus::Result bus, int64_t now)
{
  switch (res)
  {
  case core_clock::StoreResult::None:
    break;
  case core_clock::StoreResult::Written:
    LOGI(kTag, "rtc: time written to the RTC");
    break;
  case core_clock::StoreResult::Failed:
    LOGW(kTag, "rtc: %s write failed: %s", kRtcChipName, i2c_bus::result_name(bus));
    break;
  case core_clock::StoreResult::BelowBound:
    LOGW(kTag, "rtc: system time %lld below the valid bound, not written to the RTC",
         static_cast<long long>(now));
    break;
  }
}

// Reads the board RTC once at start in the order of core_clock::restore() (bus, control register check of the chip
// driver: pcf85063::init() Z-779/Z-780 or ds3231::init() Z-791, time block, validity, settimeofday): a valid time
// becomes the system time (UTC) before net starts SNTP; any other outcome leaves the clock unset with a warning.
// Called from init() after the I2C bring-up; the body is compiled only with `rtc` (no driver is linked without it),
// the lambdas adapt the driver to core_clock::RestoreIo.
void rtc_restore()
{
  if constexpr (board::kFeatures.rtc)
  {
    const core_clock::RestoreIo io{
      s_status.i2c,
      // Control register start check (rtc_chip_init()); returns the bus result as uint8_t, `trusted` set.  Init task.
      [](bool &trusted) { return static_cast<uint8_t>(rtc_chip_init(trusted)); },
      // Time block read (rtc_chip_read()); returns the bus result as uint8_t, `epoch`/`valid` set.  Init task.
      [](int64_t &epoch, bool &valid) { return static_cast<uint8_t>(rtc_chip_read(epoch, valid)); },
      // Sets the system clock (UTC) to the middle of the second read: the chip only says the time is within [epoch,
      // epoch + 1) (F7).  Returns true when settimeofday() took it.  Init task.
      [](int64_t epoch)
      {
        const timeval tv{ static_cast<time_t>(epoch), kRtcRestoreUsec };
        return settimeofday(&tv, nullptr) == 0;
      },
    };
    const core_clock::RestoreResult r = core_clock::restore(io);
    const core_clock::RtcState st = core_clock::state_after_restore(r.outcome);
    s_rtc_ok.store(st.chip_ok);
    s_rtc_time_valid.store(st.time_valid);
    s_status.rtc_time_set = r.outcome == core_clock::RestoreOutcome::Restored;
    log_restore(r);
  }
}

// Starts the SSD1306 service OLED when the board bus is up and logs a failure once (init() runs once).  The body is
// compiled only with `oled_service` (the driver is not linked without it).  Setup only.
void oled_init()
{
  if constexpr (board::kFeatures.oled_service)
  {
    if (!s_status.i2c)
    {
      LOGW(kTag, "oled: board I2C bus down, service screen off");
      return;
    }
    const i2c_bus::Result r = ssd1306::init();
    if (r != i2c_bus::Result::Ok)
    {
      LOGW(kTag, "oled: SSD1306 at 0x%02X not answering (%s), service screen off", board::kDisplay.oled_addr,
           i2c_bus::result_name(r));
    }
  }
}

} // namespace

// Initialises the board peripherals the board has, in order (I2C, board outputs off, RTC, service OLED, CH422G,
// display, touch), and runs the first I2C scan.  Returns the combined status.
Status init(bool with_display)
{
  // Scan snapshot mutex: created before the first scan at start.
  s_scan_mu = xSemaphoreCreateMutexStatic(&s_scan_mu_buf);

  s_status.has_i2c = board::kHasBoardI2c;
  s_status.has_expander = board::kDisplay.expander;
  s_status.has_rtc = board::kFeatures.rtc;
  s_status.has_oled = board::kFeatures.oled_service;
  // A board without I2C pins in its spec has no board bus: the plugins use their own buses.
  if constexpr (board::kHasBoardI2c)
  {
    s_status.i2c = i2c_bus::init();
  }
  // Board outputs off before the plugins start (like a Grenton output module at power-up): the old port state is not
  // read back.
  if (s_status.i2c)
  {
    outputs_off();
  }
  // The board RTC sets the system time before the network (SNTP) and the Grenton clock start.
  if constexpr (board::kFeatures.rtc)
  {
    rtc_restore();
  }
  // The SSD1306 service OLED: start sequence and a blank frame (about 30 ms on a present panel; a missing one answers
  // Nack on the first transfer).  Logged once here; the app loop sends nothing to a panel that failed now (Z-793).
  if constexpr (board::kFeatures.oled_service)
  {
    oled_init();
  }
  // The CH422G, the LCD and the GT911 exist only on a board with a display (rule G3 of docs/architektura.md).
  if constexpr (board::kFeatures.display)
  {
    // CH422G first: it drives the LCD and touch resets and the USB/CAN switch
    // (EXIO5 = 1: native USB disconnected from the socket)
    s_status.expander = s_status.i2c && ch422g::init();
    if (!s_status.expander)
    {
      LOGE(kTag, "IO expander CH422G not available - display and touch reset unavailable");
    }
    s_with_display = with_display;
    if (with_display)
    {
      s_status.display = display::init();
      if constexpr (board::kFeatures.touch)
      {
        s_status.touch = s_status.expander && gt911::init();
        s_touch_ok.store(s_status.touch);
        s_touch_init_pending = !s_status.expander;
      }
    }
  }
  LOGI(kTag, "i2c=%d expander=%d display=%d touch=%d", s_status.i2c, s_status.expander, s_status.display,
       s_status.touch);
  if (s_status.i2c)
  {
    do_scan();
  }
  return s_status;
}

// Returns the status collected by init(), with the current RTC state.
Status status()
{
  Status st = s_status;
  if constexpr (board::kFeatures.display)
  {
    st.expander = ch422g::ready();
    st.touch = s_touch_ok.load() && !s_touch_failed.load();
  }
  st.rtc = s_rtc_ok.load();
  st.rtc_time_valid = s_rtc_time_valid.load();
  if constexpr (board::kFeatures.oled_service)
  {
    st.oled = ssd1306::ok();
  }
  return st;
}

// See bsp.h.  The result is logged only when it changes (core_clock::store_log_needed(); an SNTP sync repeats every
// hour).  A time below the bound writes nothing and keeps `rtc` and `rtc_time_valid` as they were (Z-782).
bool rtc_store_now()
{
  if constexpr (board::kFeatures.rtc)
  {
    // Whole seconds (floor): pcf85063::write() restarts the counter half a second before its first increment, so the
    // chip runs within +-0.5 s of the system time (rounding up would add up to 1 s more); the DS3231 restarts its
    // countdown chain at the seconds write, so it runs up to 1 s behind (Z-791 board check).
    timeval tv{};
    gettimeofday(&tv, nullptr);
    const auto now = static_cast<int64_t>(tv.tv_sec);
    i2c_bus::Result bus = i2c_bus::Result::Ok;
    core_clock::StoreResult res = core_clock::StoreResult::BelowBound;
    if (core_clock::storable(now))
    {
      bus = rtc_chip_write(now);
      res = bus == i2c_bus::Result::Ok ? core_clock::StoreResult::Written : core_clock::StoreResult::Failed;
    }
    // Two separate atomics: a reader may see one store ahead of the other for an instant, never a wrong steady state.
    const core_clock::RtcState st =
      core_clock::state_after_store({ s_rtc_ok.load(), s_rtc_time_valid.load() }, res);
    s_rtc_ok.store(st.chip_ok);
    s_rtc_time_valid.store(st.time_valid);
    const auto last = static_cast<core_clock::StoreResult>(s_rtc_last_store.exchange(static_cast<uint8_t>(res)));
    if (core_clock::store_log_needed(last, res))
    {
      log_store(res, bus, now);
    }
    return res == core_clock::StoreResult::Written;
  }
  else
  {
    return false;
  }
}

// Returns a copy of the last scan result; an empty snapshot if the mutex is busy for longer
// than cfg::kI2cScanLockWaitMs.  Callable from any task.
I2cScanSnapshot i2c_scan_snapshot()
{
  if (s_scan_mu == nullptr)
  {
    return {};
  }
  I2cScanSnapshot snap;
  rtos::MutexLock lock(s_scan_mu, pdMS_TO_TICKS(cfg::kI2cScanLockWaitMs));
  if (lock.locked())
  {
    snap = s_scan;
  }
  return snap;
}

// Asks the application loop for a new scan (thread-safe, does not scan itself).
void request_i2c_scan()
{
  s_scan_requested.store(true, std::memory_order_relaxed);
}

// Runs a scan when one was requested.  Call from the application loop only.  Returns true when
// a request was taken (the scan runs only if the I2C bus came up).
bool tick_i2c_scan()
{
  if (!s_scan_requested.exchange(false, std::memory_order_relaxed))
  {
    return false;
  }
  if (s_status.i2c)
  {
    do_scan();
  }
  return true;
}

// See bsp.h.  A CH422G that failed in init() is retried (configuration + whole output byte) at most once per
// cfg::kCh422gRetryMs; once it answers (here or through a ch422g::set() of another task) the touch start that needed it
// runs again.
bool tick_expander_retry()
{
  if constexpr (board::kFeatures.display)
  {
    if (!s_status.i2c)
    {
      return false;
    }
    if (!ch422g::ready())
    {
      const uint32_t now = millis();
      if (!s_expander_retry.due(now))
      {
        return false;
      }
      s_expander_retry.mark(now);
      if (!ch422g::retry())
      {
        return false;
      }
    }
    if (!s_touch_init_pending)
    {
      return false;
    }
    s_touch_init_pending = false;
    LOGI(kTag, "IO expander CH422G answers - starting touch");
    if constexpr (board::kFeatures.touch)
    {
      s_touch_ok.store(s_with_display && gt911::init());
    }
    return true;
  }
  return false;
}

// See bsp.h.
void report_touch_failed(bool failed)
{
  s_touch_failed.store(failed);
}

} // namespace bsp
