// GT911 touch controller (I2C, INT on GPIO4, reset through CH422G EXIO1): reset and address selection, identity read
// and polling of the touch points. init() at start; read() from the ui task; int_idle_level() from the app loop before
// deep sleep.

#include "bsp/gt911/gt911.h"

#include <Arduino.h>
#include <driver/gpio.h>

#include <atomic>
#include <cstring>

#include "bsp/board.h"
#include "bsp/ch422g/ch422g.h"
#include "bsp/i2c_bus.h"
#include "core/log.h"

namespace gt911
{

namespace
{

constexpr const char *kTag = "gt911";
// GT911 datasheet reset sequence: INT held at its level for more than 5 ms before and after RESET is released.
constexpr uint32_t kResetStepMs = 10;
// GT911 datasheet: the firmware answers on I2C more than 50 ms after the reset.
constexpr uint32_t kFirmwareReadyMs = 60;
// Sampling step of the idle INT level check (several samples over a few ms must agree).
constexpr uint32_t kIntSampleStepMs = 2;

// Rejestry GT911 (adresy 16-bitowe, big-endian).
constexpr uint16_t kRegConfigXMax = 0x8048; // x_max (2 B LE), y_max (2 B LE)
constexpr uint16_t kRegProductId = 0x8140;  // 4 B ASCII + firmware (2 B LE)
constexpr uint16_t kRegStatus = 0x814E;     // bit7 = dane gotowe, bity 0..3 = liczba punktów
constexpr uint16_t kRegPoints = 0x814F;     // 8 B na punkt
constexpr uint8_t kPointStride = 8;
constexpr uint8_t kStatusReady = 0x80;
constexpr uint8_t kStatusCountMask = 0x0F;

Info s_info{};
// Written by init() (setup, or the app loop after a late CH422G start), read by the ui task through ready()/read().
std::atomic<bool> s_ready{false};

// Clears the status register (acknowledges the read, so the GT911 reports new data); true on success.
bool write_status_clear()
{
  const uint8_t zero = 0;
  return i2c_bus::write_reg16(s_info.address, kRegStatus, &zero, 1) == i2c_bus::Result::Ok;
}

// Logs a failed GPIO driver call `what` with the IDF error name (Z-165); returns true when it succeeded.
bool gpio_ok(esp_err_t err, const char *what)
{
  if (err != ESP_OK)
  {
    LOGE(kTag, "%s(INT) failed: %s", what, esp_err_to_name(err));
    return false;
  }
  return true;
}

// Sequence from the GT911 datasheet: INT low while RESET is released selects address 0x5D; INT stays low for more
// than 5 ms, then becomes an input.  False when a GPIO call or the expander write failed.
bool hw_reset()
{
  const gpio_num_t int_pin = static_cast<gpio_num_t>(board::kTouchInt);
  if (!gpio_ok(gpio_reset_pin(int_pin), "gpio_reset_pin") ||
      !gpio_ok(gpio_set_direction(int_pin, GPIO_MODE_OUTPUT), "gpio_set_direction") ||
      !gpio_ok(gpio_set_level(int_pin, 0), "gpio_set_level"))
  {
    return false;
  }
  vTaskDelay(pdMS_TO_TICKS(kResetStepMs));
  if (!ch422g::set(board::kExioTouchReset, false))
  {
    return false;
  }
  vTaskDelay(pdMS_TO_TICKS(kResetStepMs));
  if (!ch422g::set(board::kExioTouchReset, true))
  {
    return false;
  }
  vTaskDelay(pdMS_TO_TICKS(kResetStepMs));
  if (!gpio_ok(gpio_set_direction(int_pin, GPIO_MODE_INPUT), "gpio_set_direction") ||
      !gpio_ok(gpio_set_pull_mode(int_pin, GPIO_FLOATING), "gpio_set_pull_mode"))
  {
    return false;
  }
  vTaskDelay(pdMS_TO_TICKS(kFirmwareReadyMs));
  return true;
}

// Reads the product id, firmware and resolution at `addr` into s_info; true when the controller answered (resolution
// optional).
bool read_identity(uint8_t addr)
{
  uint8_t id[6] = {};
  if (i2c_bus::read_reg16(addr, kRegProductId, id, sizeof(id)) != i2c_bus::Result::Ok)
  {
    return false;
  }
  std::memcpy(s_info.product_id, id, 4);
  s_info.product_id[4] = '\0';
  s_info.firmware = static_cast<uint16_t>(id[4] | (id[5] << 8));
  s_info.address = addr;

  uint8_t res[4] = {};
  if (i2c_bus::read_reg16(addr, kRegConfigXMax, res, sizeof(res)) == i2c_bus::Result::Ok)
  {
    s_info.x_max = static_cast<uint16_t>(res[0] | (res[1] << 8));
    s_info.y_max = static_cast<uint16_t>(res[2] | (res[3] << 8));
  }
  return true;
}

} // namespace

// Resets the controller, finds it at 0x5D or 0x14 and reads its identity; true when it is ready.
bool init()
{
  s_ready.store(false);
  if (!hw_reset())
  {
    LOGE(kTag, "reset failed (CH422G not responding)");
    return false;
  }
  // po resetu z INT=0 adres to 0x5D; 0x14 – gdy linia była zakłócona
  if (!read_identity(board::kTouchAddr) && !read_identity(board::kTouchAddrAlt))
  {
    LOGE(kTag, "not responding at 0x%02x/0x%02x", board::kTouchAddr, board::kTouchAddrAlt);
    return false;
  }
  if (std::strcmp(s_info.product_id, "911") != 0)
  {
    LOGW(kTag, "unexpected product id '%s'", s_info.product_id);
  }
  write_status_clear();
  s_ready.store(true);
  LOGI(kTag, "id %s fw 0x%04x addr 0x%02x resolution %ux%u", s_info.product_id, s_info.firmware, s_info.address,
       s_info.x_max, s_info.y_max);
  return true;
}

// True after a successful init().
bool ready()
{
  return s_ready.load();
}

// Identity read by init().
const Info &info()
{
  return s_info;
}

// Reads up to `max_points` touch points into `points` (`count` = points read) and acknowledges the read.  Frame = a new
// frame (count may be 0: nothing touches), NotReady = no new data since the last read, Error = not started or an I2C
// error (count 0).
ReadResult read(Point *points, uint8_t max_points, uint8_t &count)
{
  count = 0;
  if (!s_ready.load())
  {
    return ReadResult::Error;
  }
  uint8_t status = 0;
  if (i2c_bus::read_reg16(s_info.address, kRegStatus, &status, 1) != i2c_bus::Result::Ok)
  {
    return ReadResult::Error;
  }
  if ((status & kStatusReady) == 0)
  {
    return ReadResult::NotReady; // no new data: the scan is still running
  }
  uint8_t n = status & kStatusCountMask;
  if (n > kMaxPoints)
  {
    n = 0; // damaged frame: read as no points
  }
  if (n > max_points)
  {
    n = max_points;
  }
  bool ok = true;
  if (n > 0)
  {
    uint8_t raw[kMaxPoints * kPointStride];
    ok = i2c_bus::read_reg16(s_info.address, kRegPoints, raw, n * kPointStride) == i2c_bus::Result::Ok;
    if (ok)
    {
      for (uint8_t i = 0; i < n; ++i)
      {
        const uint8_t *p = raw + i * kPointStride;
        points[i].id = p[0];
        points[i].x = static_cast<uint16_t>(p[1] | (p[2] << 8));
        points[i].y = static_cast<uint16_t>(p[3] | (p[4] << 8));
        points[i].size = static_cast<uint16_t>(p[5] | (p[6] << 8));
      }
      count = n;
    }
  }
  // Acknowledges the read: without it the GT911 reports no further data.
  if (!write_status_clear() || !ok)
  {
    count = 0;
    return ReadResult::Error;
  }
  return ReadResult::Frame;
}

// Level of the INT line when it stays the same for `sample_ms`; -1 when it changes meanwhile.
int int_idle_level(uint32_t sample_ms)
{
  const gpio_num_t int_pin = static_cast<gpio_num_t>(board::kTouchInt);
  const int first = gpio_get_level(int_pin);
  const uint32_t start = millis();
  while (millis() - start < sample_ms)
  {
    if (gpio_get_level(int_pin) != first)
    {
      return -1;
    }
    vTaskDelay(pdMS_TO_TICKS(kIntSampleStepMs));
  }
  return first;
}

} // namespace gt911
