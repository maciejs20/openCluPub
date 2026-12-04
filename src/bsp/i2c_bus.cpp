// Board I2C bus (Wire on the board pins): one mutex with a time limit around every transfer, transfer results as Result
// and an error counter for the dashboard. Any task; this mutex is the last in every lock order (ch422g -> i2c_bus).

#include "bsp/i2c_bus.h"

#include <Wire.h>

#include <atomic>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "core/rtos_lock.h"

namespace i2c_bus
{

namespace
{

constexpr const char *kTag = "i2c";
// Wire ma bufor 128 B – większych porcji nie przesyłamy jednym wywołaniem.
constexpr size_t kMaxChunk = 120;

SemaphoreHandle_t s_mutex = nullptr;
StaticSemaphore_t s_mutex_buf;
bool s_ready = false;
std::atomic<uint32_t> s_errors{0};

// Kody Wire.endTransmission(): 0 ok, 2 NACK adresu, 3 NACK danych, 1/4/5 inne.
Result from_wire(uint8_t code)
{
  switch (code)
  {
  case 0:
    return Result::Ok;
  case 2:
  case 3:
    return Result::Nack;
  default:
    return Result::Error;
  }
}

// Counts a failed transfer (anything but Ok) and returns `r`.
Result count(Result r)
{
  if (r != Result::Ok)
  {
    s_errors.fetch_add(1, std::memory_order_relaxed);
  }
  return r;
}

} // namespace

// API text of a Result ("ok", "busy", "nack", "error", "not-ready").
const char *result_name(Result r)
{
  switch (r)
  {
  case Result::Ok:
    return "ok";
  case Result::Busy:
    return "busy";
  case Result::Nack:
    return "nack";
  case Result::Error:
    return "error";
  case Result::NotReady:
    return "not-ready";
  }
  return "?";
}

// Creates the mutex and starts Wire at cfg::kI2cFrequencyHz with cfg::kI2cTimeoutMs; true when the bus is up (failure
// logged).
bool init()
{
  if (s_mutex == nullptr)
  {
    s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_buf);
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kI2cLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  s_ready = Wire.begin(board::kI2cSda, board::kI2cScl, cfg::kI2cFrequencyHz);
  if (s_ready)
  {
    Wire.setTimeOut(cfg::kI2cTimeoutMs);
  }
  else
  {
    LOGE(kTag, "Wire.begin failed (SDA=%d SCL=%d)", board::kI2cSda, board::kI2cScl);
  }
  return s_ready;
}

// Addresses `addr` without data: Ok when a device answers, Nack when none does (not counted as an error).
Result probe(uint8_t addr)
{
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kI2cLockWaitMs));
  if (!lock.locked())
  {
    return Result::Busy;
  }
  if (!s_ready)
  {
    return Result::NotReady;
  }
  Wire.beginTransmission(addr);
  return from_wire(Wire.endTransmission(true)); // brak odpowiedzi to nie błąd magistrali
}

// Probes every device address and sets its bit in `found`; false (logged) when the bus fails or stays busy, the map
// then partial.
bool scan(uint8_t (&found)[kAddrMapBytes])
{
  for (uint8_t &byte : found)
  {
    byte = 0;
  }
  for (uint8_t addr = kFirstDeviceAddr; addr <= kLastDeviceAddr; ++addr)
  {
    const Result r = probe(addr);
    if (r == Result::Ok)
    {
      found[addr / 8] = static_cast<uint8_t>(found[addr / 8] | (1u << (addr % 8)));
    }
    else if (r != Result::Nack)
    {
      LOGW(kTag, "scan stopped at 0x%02X: %s", addr, result_name(r));
      return false;
    }
  }
  return true;
}

namespace
{

// Writes `prefix_len` prefix bytes (a register address, none for a plain write) and then `len` bytes to `addr` in one
// transaction under the bus mutex; failures are counted.  Shared by write() and write_reg16().
Result write_prefixed(uint8_t addr, const uint8_t *prefix, size_t prefix_len, const uint8_t *data, size_t len)
{
  if (len > kMaxChunk - prefix_len)
  {
    return Result::Error;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kI2cLockWaitMs));
  if (!lock.locked())
  {
    return count(Result::Busy);
  }
  if (!s_ready)
  {
    return Result::NotReady;
  }
  Wire.beginTransmission(addr);
  if (prefix_len != 0)
  {
    Wire.write(prefix, prefix_len);
  }
  if (len != 0 && Wire.write(data, len) != len)
  {
    Wire.endTransmission(true);
    return count(Result::Error);
  }
  return count(from_wire(Wire.endTransmission(true)));
}

} // namespace

// Writes `len` bytes (at most kMaxChunk) to `addr`; failures are counted.
Result write(uint8_t addr, const uint8_t *data, size_t len)
{
  return write_prefixed(addr, nullptr, 0, data, len);
}

// Writes a 16-bit register address (big-endian) and `len` bytes to `addr`; failures are counted.
Result write_reg16(uint8_t addr, uint16_t reg, const uint8_t *data, size_t len)
{
  const uint8_t prefix[2] = {static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg & 0xFF)};
  return write_prefixed(addr, prefix, sizeof prefix, data, len);
}

namespace
{

// One register read: the device, the register pointer (`ptr_len` bytes), the destination of `len` bytes, the longest
// wait for the bus mutex and whether a busy bus counts as an error.
struct PointerRead
{
  uint8_t addr;
  const uint8_t *ptr;
  size_t ptr_len;
  uint8_t *out;
  size_t len;
  uint32_t lock_wait_ms;
  bool count_busy;
};

// Writes the register pointer of `rq`, then reads its bytes (repeated START) under the bus mutex, waiting at most
// rq.lock_wait_ms for it; a short read is drained and counted as an error, a busy bus is counted only when
// rq.count_busy.  Shared by read_reg16() and both read_reg8().
Result read_after_pointer(const PointerRead &rq)
{
  const uint8_t addr = rq.addr;
  const size_t len = rq.len;
  uint8_t *const out = rq.out;
  if (len == 0 || len > kMaxChunk)
  {
    return Result::Error;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(rq.lock_wait_ms));
  if (!lock.locked())
  {
    return rq.count_busy ? count(Result::Busy) : Result::Busy;
  }
  if (!s_ready)
  {
    return Result::NotReady;
  }
  Wire.beginTransmission(addr);
  Wire.write(rq.ptr, rq.ptr_len);
  const Result w = from_wire(Wire.endTransmission(false)); // repeated START
  if (w != Result::Ok)
  {
    return count(w);
  }
  const size_t got = Wire.requestFrom(addr, len, true);
  if (got != len)
  {
    while (Wire.available() > 0)
    {
      Wire.read();
    }
    return count(Result::Error);
  }
  for (size_t i = 0; i < len; ++i)
  {
    out[i] = static_cast<uint8_t>(Wire.read());
  }
  return Result::Ok;
}

} // namespace

// Writes the 16-bit register address (big-endian), then reads `len` bytes (read_after_pointer()).
Result read_reg16(uint8_t addr, uint16_t reg, uint8_t *out, size_t len)
{
  const uint8_t ptr[2] = { static_cast<uint8_t>(reg >> 8), static_cast<uint8_t>(reg & 0xFF) };
  return read_after_pointer({ addr, ptr, sizeof ptr, out, len, cfg::kI2cLockWaitMs, true });
}

// Writes the 8-bit register address, then reads `len` bytes (read_after_pointer()).
Result read_reg8(uint8_t addr, uint8_t reg, uint8_t *out, size_t len)
{
  return read_after_pointer({ addr, &reg, 1, out, len, cfg::kI2cLockWaitMs, true });
}

// read_reg8() with the caller's wait; a busy bus is not counted (the expander plugin keeps its last state).
Result read_reg8(uint8_t addr, uint8_t reg, uint8_t *out, size_t len, uint32_t lock_wait_ms)
{
  return read_after_pointer({ addr, &reg, 1, out, len, lock_wait_ms, false });
}

// One requestFrom() under the mutex with the caller's wait; failures are counted (a busy bus is not: the pin sample
// then keeps its last word).
Result read(uint8_t addr, uint8_t *out, size_t len, uint32_t lock_wait_ms)
{
  if (len == 0 || len > kMaxChunk)
  {
    return Result::Error;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(lock_wait_ms));
  if (!lock.locked())
  {
    return Result::Busy;
  }
  if (!s_ready)
  {
    return Result::NotReady;
  }
  const size_t got = Wire.requestFrom(addr, len, true);
  if (got != len)
  {
    while (Wire.available() > 0)
    {
      Wire.read();
    }
    // No byte at all: the address was not acknowledged.
    return count(got == 0 ? Result::Nack : Result::Error);
  }
  for (size_t i = 0; i < len; ++i)
  {
    out[i] = static_cast<uint8_t>(Wire.read());
  }
  return Result::Ok;
}

// Failed transfers since start.
uint32_t error_count()
{
  return s_errors.load(std::memory_order_relaxed);
}

} // namespace i2c_bus
