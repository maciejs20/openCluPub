// CH422G I/O expander of the board (I2C): the EXIO outputs (resets of LCD and touch, SD card CS, backlight, USB/CAN
// switch) with a cached copy of the output byte under a mutex. Any task; lock order: this mutex, then the I2C bus
// mutex.

#include "bsp/ch422g/ch422g.h"

#include <atomic>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/i2c_bus.h"
#include "core/log.h"
#include "core/rtos_lock.h"

namespace ch422g
{

namespace
{

constexpr const char *kTag = "ch422g";
constexpr uint8_t kAddrConfig = 0x24;
constexpr uint8_t kAddrOutputs = 0x38;
constexpr uint8_t kConfigIoOutputEnable = 0x01;

// Bit mask of EXIO line `exio`; 0 for a line the board does not have (kNoDisplayLine on a board without the
// expander, where this driver is built but never started).
constexpr uint8_t bit(uint8_t exio)
{
  return exio < 8 ? static_cast<uint8_t>(1u << exio) : 0;
}

// Stan początkowy: resety zwolnione (1), CS karty nieaktywny (1),
// podświetlenie wyłączone (0) – włącza je dopiero zarządca zasilania po
// narysowaniu pierwszej klatki. EXIO5 = 1: FSUSB42 przełącza GPIO19/20 na CAN,
// więc kabel w gnieździe USB-C #2 nie dochodzi do USB-Serial-JTAG (ten blok
// dzieli PHY z Wi-Fi i przy podłączeniu zatrzymuje nadawanie). Dziennik
// i wgrywanie są na UART (CH343). CAN nie jest używany. Linie niepodłączone = 1.
constexpr uint8_t kInitialOutputs = static_cast<uint8_t>(
    bit(0) | bit(board::kExioTouchReset) | bit(board::kExioLcdReset) | bit(board::kExioSdCs) |
    bit(board::kExioUsbSel) | bit(6) | bit(7));

// Kolejność blokad: ten muteks -> muteks magistrali I2C (nigdy odwrotnie).
constexpr TickType_t kLockWait = pdMS_TO_TICKS(cfg::kCh422gLockWaitMs);
SemaphoreHandle_t s_mutex = nullptr;
StaticSemaphore_t s_mutex_buf;
uint8_t s_outputs = kInitialOutputs;
// Written by init(), set() and retry() under s_mutex, read by ready() from any task (bsp::status()).
std::atomic<bool> s_ready{false};

// An output write failure was logged and no write succeeded since (Z-933: a dead expander is retried every second
// by the backlight retry; one line per episode).  Read and written only under the module mutex.
bool s_write_fail_logged = false;

// Writes the output byte to the expander; false on an I2C error, logged once per failure episode.  Caller holds the
// mutex.
bool write_outputs(uint8_t value)
{
  const i2c_bus::Result r = i2c_bus::write(kAddrOutputs, &value, 1);
  if (r != i2c_bus::Result::Ok)
  {
    if (!s_write_fail_logged)
    {
      s_write_fail_logged = true;
      LOGW(kTag, "write outputs 0x%02x failed: %s", value, i2c_bus::result_name(r));
    }
    return false;
  }
  if (s_write_fail_logged)
  {
    s_write_fail_logged = false;
    LOGI(kTag, "write outputs ok again");
  }
  return true;
}

// Switches the expander to push-pull outputs; false (logged) on an I2C error.  Caller holds the mutex.
bool write_config()
{
  const uint8_t cfg_byte = kConfigIoOutputEnable;
  const i2c_bus::Result r = i2c_bus::write(kAddrConfig, &cfg_byte, 1);
  if (r != i2c_bus::Result::Ok)
  {
    LOGE(kTag, "config write failed: %s", i2c_bus::result_name(r));
    return false;
  }
  return true;
}

} // namespace

// Creates the mutex and writes the configuration and the initial outputs; true when the expander answered.
bool init()
{
  if (s_mutex == nullptr)
  {
    s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_buf);
  }
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (!lock.locked())
  {
    return false;
  }
  s_outputs = kInitialOutputs;
  s_ready.store(write_config() && write_outputs(s_outputs));
  return s_ready.load();
}

// True after a successful init(), set() or retry().
bool ready()
{
  return s_ready.load();
}

// See ch422g.h: while not ready, writes the configuration and the whole cached output byte again.
bool retry()
{
  if (s_mutex == nullptr)
  {
    return false;
  }
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (!lock.locked())
  {
    return false;
  }
  if (!s_ready.load())
  {
    s_ready.store(write_config() && write_outputs(s_outputs));
  }
  return s_ready.load();
}

// Sets EXIO line `exio` (0..7) high or low; the write and the cached copy change together under the mutex.  While the
// expander is not ready the configuration is written first and the whole byte follows.  false for a bad line, a busy
// lock or an I2C error (the copy is then unchanged).
bool set(uint8_t exio, bool high)
{
  if (exio > 7)
  {
    return false;
  }
  // wyliczenie, zapis i aktualizacja kopii pod jedną blokadą – inaczej dwa
  // równoczesne wywołania mogłyby nadpisać sobie zmiany w sprzęcie
  rtos::MutexLock lock(s_mutex, kLockWait);
  if (!lock.locked())
  {
    return false;
  }
  const uint8_t next =
      high ? static_cast<uint8_t>(s_outputs | bit(exio)) : static_cast<uint8_t>(s_outputs & ~bit(exio));
  // An expander that failed at start (or later) gets its configuration and the whole byte again; success makes it
  // ready.
  if (!s_ready.load())
  {
    if (!write_config() || !write_outputs(next))
    {
      return false;
    }
    s_outputs = next;
    s_ready.store(true);
    return true;
  }
  if (next == s_outputs)
  {
    return true;
  }
  if (!write_outputs(next))
  {
    return false;
  }
  s_outputs = next;
  return true;
}

} // namespace ch422g
