// Own I2C buses of the PCF857x plugin (see own_i2c.h): controller choice, start/stop, bounded transfers and the
// scan of an own bus.
//
// Thread safety: s_up[] and s_scan_req[] are std::atomic (load/store only; internal RAM); the controllers are used
// only under s_mu[i] (bounded waits); s_scan[] is guarded by s_scan_mu.  start()/stop() take s_mu[i], so they never
// cut a transfer of another task.

#include "plugins/pcf857x/own_i2c.h"

#include <Arduino.h>
#include <Wire.h>

#include <atomic>

#include "app/app_config.h"
#include "board_expander.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "plugins/host/long_work.h"

namespace plugins::own_i2c
{
namespace
{

constexpr const char *kTag = "pcf857x";

static_assert(board::kSpec.bus_max.i2c_own <= board_model::kMaxI2cBuses, "own I2C buses beyond the list storage");
static_assert(!board::kHasBoardI2c || board::kSpec.bus_max.i2c_own <= 1,
              "with a board I2C bus (I2C0) only I2C1 is left for an own bus");

// Wire.endTransmission() codes: 0 ok, 2 address NACK, 3 data NACK, 1/4/5 other.
constexpr uint8_t kWireAddrNack = 2;
constexpr uint8_t kWireDataNack = 3;

StaticSemaphore_t s_mu_buf[board_model::kMaxI2cBuses];
SemaphoreHandle_t s_mu[board_model::kMaxI2cBuses] = {};
std::atomic<bool> s_up[board_model::kMaxI2cBuses];
// The controller was begun and end() has not run yet (Z-863 A4-08): a stop that missed the mutex leaves it set, so a
// restart ends it first instead of begin() on a running controller keeping the old pins.  Only under s_mu[index].
bool s_begun[board_model::kMaxI2cBuses] = {};
std::atomic<bool> s_scan_req[board_model::kMaxI2cBuses];
StaticSemaphore_t s_scan_mu_buf;
SemaphoreHandle_t s_scan_mu = nullptr;
ScanSnapshot s_scan[board_model::kMaxI2cBuses];

// Controller of own bus `index`: I2C1 when the board bus holds I2C0, else I2C0 for the first and I2C1 for the second.
TwoWire &wire_of(uint8_t index)
{
  if (board::kHasBoardI2c || index == 1)
  {
    return Wire1;
  }
  return Wire;
}

// Creates the mutexes on first use (cluplug task, before any other task can reach a bus: running() is false).
void ensure_mutexes()
{
  if (s_scan_mu != nullptr)
  {
    return;
  }
  for (uint8_t i = 0; i < board_model::kMaxI2cBuses; ++i)
  {
    s_mu[i] = xSemaphoreCreateMutexStatic(&s_mu_buf[i]);
  }
  s_scan_mu = xSemaphoreCreateMutexStatic(&s_scan_mu_buf);
}

// Result of an endTransmission() code.
i2c_bus::Result from_wire(uint8_t code)
{
  if (code == 0)
  {
    return i2c_bus::Result::Ok;
  }
  return code == kWireAddrNack || code == kWireDataNack ? i2c_bus::Result::Nack : i2c_bus::Result::Error;
}

// Address probe on a running own bus (cluplug task, scan only).
i2c_bus::Result probe(uint8_t index, uint8_t addr)
{
  rtos::MutexLock lock(s_mu[index], pdMS_TO_TICKS(cfg::kOwnI2cLockWaitMs));
  if (!lock.locked())
  {
    return i2c_bus::Result::Busy;
  }
  if (!s_up[index].load(std::memory_order_acquire))
  {
    return i2c_bus::Result::NotReady;
  }
  TwoWire &w = wire_of(index);
  w.beginTransmission(addr);
  return from_wire(w.endTransmission(true));
}

// Scans own bus `index` address by address; stops at the first failure that is not a NACK (a hung bus must not cost
// the wire timeout on every address).
void scan_bus(uint8_t index)
{
  ScanSnapshot snap;
  snap.started_ms = static_cast<uint32_t>(millis());
  snap.complete = s_up[index].load(std::memory_order_acquire);
  for (uint8_t addr = i2c_bus::kFirstDeviceAddr; snap.complete && addr <= i2c_bus::kLastDeviceAddr; ++addr)
  {
    const i2c_bus::Result r = probe(index, addr);
    if (r == i2c_bus::Result::Ok)
    {
      snap.found[addr / 8] = static_cast<uint8_t>(snap.found[addr / 8] | (1u << (addr % 8)));
    }
    else if (r != i2c_bus::Result::Nack)
    {
      LOGW(kTag, "i2c%u scan stopped at 0x%02X: %s", static_cast<unsigned>(index + 1), addr, i2c_bus::result_name(r));
      snap.complete = false;
    }
  }
  snap.duration_ms = static_cast<uint32_t>(millis()) - snap.started_ms;
  rtos::MutexLock lock(s_scan_mu, pdMS_TO_TICKS(cfg::kI2cScanLockWaitMs));
  if (lock.locked())
  {
    snap.seq = s_scan[index].seq + 1;
    s_scan[index] = snap;
  }
}

} // namespace

// begin() with the bus pins and clock, then the wire timeout.
bool start(uint8_t index, const board_model::I2cBus &bus)
{
  if (index >= board::kSpec.bus_max.i2c_own)
  {
    return false;
  }
  ensure_mutexes();
  stop(index);
  rtos::MutexLock lock(s_mu[index], pdMS_TO_TICKS(cfg::kOwnI2cLockWaitMs));
  if (!lock.locked())
  {
    LOGE(kTag, "%s: bus mutex busy, not started", bus.id);
    return false;
  }
  TwoWire &w = wire_of(index);
  if (s_begun[index])
  {
    // The end() a stop could not do (mutex busy) runs now, so begin() takes the new pins (Z-863 A4-08).
    w.end();
    s_begun[index] = false;
  }
  if (!w.begin(bus.sda, bus.scl, bus.hz))
  {
    LOGE(kTag, "%s: start failed (SDA=%u SCL=%u)", bus.id, static_cast<unsigned>(bus.sda),
         static_cast<unsigned>(bus.scl));
    return false;
  }
  s_begun[index] = true;
  w.setTimeOut(cfg::kI2cTimeoutMs);
  s_up[index].store(true, std::memory_order_release);
  LOGI(kTag, "%s started on SDA=%u SCL=%u, %lu Hz", bus.id, static_cast<unsigned>(bus.sda),
       static_cast<unsigned>(bus.scl), static_cast<unsigned long>(bus.hz));
  return true;
}

// end() under the mutex; a bus that does not run is left alone.
void stop(uint8_t index)
{
  if (index >= board_model::kMaxI2cBuses || !s_up[index].load(std::memory_order_acquire))
  {
    return;
  }
  rtos::MutexLock lock(s_mu[index], pdMS_TO_TICKS(cfg::kOwnI2cLockWaitMs));
  // Marked down even when the mutex stays busy: no new transfer starts; end() only under the mutex.
  s_up[index].store(false, std::memory_order_release);
  if (lock.locked())
  {
    wire_of(index).end();
    s_begun[index] = false;
  }
  LOGI(kTag, "i2c%u stopped", static_cast<unsigned>(index + 1));
}

// s_begun is read only under the mutex; a bus that runs or holds no begun controller is left alone, a busy mutex
// silently waits for the next pass.
void release_stopped()
{
  for (uint8_t i = 0; i < board::kSpec.bus_max.i2c_own; ++i)
  {
    if (s_up[i].load(std::memory_order_acquire))
    {
      continue;
    }
    rtos::MutexLock lock(s_mu[i], pdMS_TO_TICKS(cfg::kOwnI2cLockWaitMs));
    if (!lock.locked() || !s_begun[i])
    {
      continue;
    }
    wire_of(i).end();
    s_begun[i] = false;
    LOGI(kTag, "i2c%u released", static_cast<unsigned>(i + 1));
  }
}

// Atomic flag.
bool running(uint8_t index)
{
  return index < board_model::kMaxI2cBuses && s_up[index].load(std::memory_order_acquire);
}

namespace
{

// One read of `rq` on running own bus `index` under its mutex (wait rq.lock_wait_ms); with a register other than
// board_model::kNoPortReg the register byte goes first with a repeated START (a TCA9554 register).
i2c_bus::Result read_own(uint8_t index, const RegRead &rq)
{
  const uint8_t addr = rq.addr;
  const size_t len = rq.len;
  if (!running(index))
  {
    return i2c_bus::Result::NotReady;
  }
  rtos::MutexLock lock(s_mu[index], pdMS_TO_TICKS(rq.lock_wait_ms));
  if (!lock.locked())
  {
    return i2c_bus::Result::Busy;
  }
  if (!s_up[index].load(std::memory_order_acquire))
  {
    return i2c_bus::Result::NotReady;
  }
  TwoWire &w = wire_of(index);
  if (rq.reg != board_model::kNoPortReg)
  {
    w.beginTransmission(addr);
    w.write(rq.reg);
    const i2c_bus::Result r = from_wire(w.endTransmission(false)); // repeated START
    if (r != i2c_bus::Result::Ok)
    {
      return r;
    }
  }
  const size_t got = w.requestFrom(addr, len, true);
  if (got != len)
  {
    while (w.available() > 0)
    {
      w.read();
    }
    return got == 0 ? i2c_bus::Result::Nack : i2c_bus::Result::Error;
  }
  for (size_t i = 0; i < len; ++i)
  {
    rq.out[i] = static_cast<uint8_t>(w.read());
  }
  return i2c_bus::Result::Ok;
}

} // namespace

// The board bus through bsp; an own bus under its mutex with requestFrom().
i2c_bus::Result read(uint8_t index, uint8_t addr, uint8_t *out, size_t len, uint32_t lock_wait_ms)
{
  if (index == kBoardBus)
  {
    return board::kHasBoardI2c ? i2c_bus::read(addr, out, len, lock_wait_ms) : i2c_bus::Result::NotReady;
  }
  return read_own(index, { addr, board_model::kNoPortReg, out, len, lock_wait_ms });
}

// The board bus through bsp (read_reg8 with the caller's wait); an own bus under its mutex.
i2c_bus::Result read_reg(uint8_t index, const RegRead &rq)
{
  if (index == kBoardBus)
  {
    return board::kHasBoardI2c ? i2c_bus::read_reg8(rq.addr, rq.reg, rq.out, rq.len, rq.lock_wait_ms)
                               : i2c_bus::Result::NotReady;
  }
  return read_own(index, rq);
}

// The board bus through bsp; an own bus under its mutex.
i2c_bus::Result write(uint8_t index, uint8_t addr, const uint8_t *data, size_t len)
{
  if (index == kBoardBus)
  {
    return board::kHasBoardI2c ? i2c_bus::write(addr, data, len) : i2c_bus::Result::NotReady;
  }
  if (!running(index))
  {
    return i2c_bus::Result::NotReady;
  }
  rtos::MutexLock lock(s_mu[index], pdMS_TO_TICKS(cfg::kOwnI2cLockWaitMs));
  if (!lock.locked())
  {
    return i2c_bus::Result::Busy;
  }
  // Stopped while this writer waited for the mutex (Z-863 A4-08), as in read().
  if (!s_up[index].load(std::memory_order_acquire))
  {
    return i2c_bus::Result::NotReady;
  }
  TwoWire &w = wire_of(index);
  w.beginTransmission(addr);
  if (len != 0 && w.write(data, len) != len)
  {
    w.endTransmission(true);
    return i2c_bus::Result::Error;
  }
  return from_wire(w.endTransmission(true));
}

// Flag only; the cluplug task scans.
void request_scan(uint8_t index)
{
  if (index < board_model::kMaxI2cBuses)
  {
    s_scan_req[index].store(true, std::memory_order_release);
  }
}

// One requested scan per pass at most (each is bounded: 112 probes, the first bus failure stops it).
void service_scan()
{
  ensure_mutexes();
  for (uint8_t i = 0; i < board_model::kMaxI2cBuses; ++i)
  {
    if (s_scan_req[i].load(std::memory_order_acquire))
    {
      s_scan_req[i].store(false, std::memory_order_release);
      supervisor::mark(supervisor::Task::CluPlug, supervisor::Stage::CluPlugI2c);
      // A scan probes every address: long work, below httpd (Z-770).
      const host::LongWorkGuard low;
      scan_bus(i);
      return;
    }
  }
}

// Copy under the scan mutex.
bool scan_snapshot(uint8_t index, ScanSnapshot &out)
{
  if (index >= board_model::kMaxI2cBuses || s_scan_mu == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(s_scan_mu, pdMS_TO_TICKS(cfg::kI2cScanLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  out = s_scan[index];
  return true;
}

} // namespace plugins::own_i2c
