// Screen part of the self-test (selftest_screen.h): CH422G and GT911 probes, LCD driver state and the PSRAM load of
// the RGB screen.  Built only on a board with a display (scripts/build/features.py).

#include "diag/selftest_screen.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <sdkconfig.h>

#include <cstring>

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/bsp.h"
#include "bsp/display/display.h"
#include "bsp/gt911/gt911.h"
#include "bsp/i2c_bus.h"

namespace diag::internal
{

namespace
{

// lcd_psram measurement: a chunk half the size of the bounce buffer.  A 32 000 B buffer does not fit the largest
// free SRAM block (31 732 B on 0.1.70, Z-04), and the PSRAM read bandwidth through the cache does not depend on a
// chunk of this size.
constexpr uint32_t kLcdCopyLines = cfg::kLcdBounceLines / 2;
static_assert(board::kLcdHeight % kLcdCopyLines == 0, "selftest: porcja pomiaru musi dzielić wysokość ekranu");
// Address the expander answers at (board spec, Z-578).
constexpr uint8_t kCh422gProbeAddr = board::kDisplay.expander_probe_addr;

} // namespace

// Probes the CH422G at kCh422gProbeAddr and the GT911 at the address it answered at start.
bool check_expander_touch(Report &r)
{
  const i2c_bus::Result ex = i2c_bus::probe(kCh422gProbeAddr);
  add(r, "ch422g", ex == i2c_bus::Result::Ok ? Result::Pass : Result::Fail, "0x%02X: %s", kCh422gProbeAddr,
      i2c_bus::result_name(ex));
  if (!gt911::ready())
  {
    add(r, "gt911", Result::Fail, "dotyk nie zainicjowany");
    return false;
  }
  const gt911::Info &ti = gt911::info();
  const i2c_bus::Result tr = i2c_bus::probe(ti.address);
  add(r, "gt911", tr == i2c_bus::Result::Ok ? Result::Pass : Result::Fail, "id %s fw 0x%04X, %ux%u, 0x%02X: %s",
      ti.product_id, ti.firmware, ti.x_max, ti.y_max, ti.address, i2c_bus::result_name(tr));
  return true;
}

// Reports whether the RGB panel driver started.
void check_display(Report &r)
{
  const bool ok = bsp::status().display;
  if (ok)
  {
    add(r, "lcd", Result::Pass, "panel RGB %ux%u aktywny", static_cast<unsigned>(board::kLcdWidth),
        static_cast<unsigned>(board::kLcdHeight));
    return;
  }
  add(r, "lcd", Result::Fail, "%s", "panel nie wystartował");
}

// PSRAM load of the RGB screen: every frame the driver interrupt copies the whole frame from PSRAM into the SRAM
// bounce buffers.  The same read (both frames, in chunks of kLcdCopyLines lines) measures the PSRAM bandwidth left
// while the screen runs and, with the frame rate, the share the screen takes.  It does not measure core time: the
// driver preloads the next part of the frame into the cache in the background (Cache_Start_DCache_Preload), so the
// copy in the interrupt is faster than this read.
// The core time was measured on 0.1.73-0.1.74 (about 10-11.5% of core 1 at 15 MHz, Z-10).
void check_lcd_copy(Report &r)
{
  const size_t fb_bytes = display::frame_buffer_bytes();
  const size_t chunk = static_cast<size_t>(board::kLcdWidth) * kLcdCopyLines * sizeof(uint16_t);
  if (display::frame_buffer(0) == nullptr)
  {
    add(r, "lcd_psram", Result::Warn, "brak ramek ekranu – pomiar pominięty");
    return;
  }
  uint8_t *buf = static_cast<uint8_t *>(heap_caps_malloc(chunk, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  if (buf == nullptr)
  {
    add(r, "lcd_psram", Result::Warn, "brak %u B SRAM na pomiar", static_cast<unsigned>(chunk));
    return;
  }
  const int64_t start = esp_timer_get_time();
  size_t copied = 0;
  for (uint8_t i = 0; i < display::kFrameBufferCount; ++i)
  {
    const uint8_t *fb = static_cast<const uint8_t *>(display::frame_buffer(i));
    for (size_t off = 0; off + chunk <= fb_bytes; off += chunk)
    {
      std::memcpy(buf, fb + off, chunk);
      copied += chunk;
    }
  }
  const int64_t took_us = esp_timer_get_time() - start;
  heap_caps_free(buf);

  const uint64_t htotal = board::kLcdWidth + board::kLcdHsyncPulse + board::kLcdHsyncBack + board::kLcdHsyncFront;
  const uint64_t vtotal = board::kLcdHeight + board::kLcdVsyncPulse + board::kLcdVsyncBack + board::kLcdVsyncFront;
  // frame bytes per second = frame size * frames per second
  const uint64_t need_bps = static_cast<uint64_t>(fb_bytes) * display::pclk_hz() / (htotal * vtotal);
  const uint64_t rate_bps = took_us > 0 ? static_cast<uint64_t>(copied) * 1000000u / static_cast<uint64_t>(took_us) : 0;
  // Full bandwidth = what the test got plus what the screen takes meanwhile.
  const uint64_t full_bps = rate_bps + need_bps;
  const uint32_t share = rate_bps > 0 ? static_cast<uint32_t>(need_bps * 1000u / full_bps) : 1000u;
  constexpr uint64_t kBytesPerMb = 1000u * 1000u;
  constexpr uint32_t kHzPerMhz = 1000u * 1000u;
  add(r, "lcd_psram", share > cfg::kLcdCopyWarnPermille ? Result::Warn : Result::Pass,
      "PSRAM %d MHz: zostaje %lu MB/s, ekran %lu MHz bierze %lu%%", CONFIG_SPIRAM_SPEED,
      static_cast<unsigned long>(rate_bps / kBytesPerMb), static_cast<unsigned long>(display::pclk_hz() / kHzPerMhz),
      static_cast<unsigned long>((share + 5) / 10));
}

} // namespace diag::internal
