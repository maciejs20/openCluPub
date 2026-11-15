// RGB display driver (ST7262, 800x480): panel start, area copy into the single shown frame, backlight.
// Implements bsp/display/display.h; frame calls and the restart stop from the ui task, backlight from any task, pixel
// clock and LCD reset changes from the app loop (power manager).  The panel handle is atomic; the pixel clock change
// and the stop exclude each other with s_panel_mu, so the driver object is never freed under set_pclk().

#include "bsp/display/display.h"

#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/ch422g/ch422g.h"
#include "core/log.h"
#include "core/rtos_lock.h"
#include "power_policy.h"

namespace display
{

namespace
{

constexpr const char *kTag = "display";
constexpr size_t kDmaBurstBytes = 64;

constexpr size_t kBytesPerPixel = 2; // RGB565
constexpr uint32_t kLcdResetPulseMs = board::kDisplay.lcd_reset_pulse_ms;     // LCD_RST low time
constexpr uint32_t kLcdResetStartupMs = board::kDisplay.lcd_reset_startup_ms; // panel start after the reset release
// The driver needs a frame height that is a multiple of the bounce buffer.
static_assert(board::kLcdHeight % cfg::kLcdBounceLines == 0, "display: bounce lines must divide screen height");
// lcd_vt_height has 10 bits: vsw+vbp+height+vfp must not exceed 1024.
static_assert(board::kLcdVsyncPulse + board::kLcdVsyncBack + board::kLcdHeight + board::kLcdVsyncFront <= 1024,
              "display: vertical total does not fit lcd_vt_height");

// Line length and line count of one frame (visible + porches + sync), in pixel clocks.
constexpr uint32_t kHTotal = board::kLcdHsyncPulse + board::kLcdHsyncBack + board::kLcdWidth + board::kLcdHsyncFront;
constexpr uint32_t kVTotal = board::kLcdVsyncPulse + board::kLcdVsyncBack + board::kLcdHeight + board::kLcdVsyncFront;
// The pixel clock returns to the active value only at the next VSYNC: one slow frame must fit the wake
// budget.
static_assert(power::lcd_frame_us(kScreenOffPclkHz, kHTotal, kVTotal) <= cfg::kScreenWakeMaxFrameMs * 1000u,
              "display: screen-off pixel clock too slow for the wake budget");

// Driver handle: set by init() (setup), cleared by shutdown() (ui task); read by any task.
std::atomic<esp_lcd_panel_handle_t> s_panel{nullptr};
// Held by set_pclk() (app loop) and shutdown() (ui task) around their use of the driver object (no other lock is
// taken under it).
SemaphoreHandle_t s_panel_mu = nullptr;
StaticSemaphore_t s_panel_mu_buf;
// Last pixel clock accepted by the driver; written by the app loop, read by any task (self-test).
std::atomic<uint32_t> s_pclk_hz{board::kLcdPclkHz};
std::atomic<void *> s_fb{nullptr}; // the single panel frame (PSRAM), set by init(), cleared by shutdown()
std::atomic<bool> s_backlight{false};
// A backlight write failure was logged and no write succeeded since (Z-933); file static in SRAM (exchange on an
// atomic needs internal RAM).
std::atomic<bool> s_backlight_fail_logged{false};
bool s_draw_ok = true; // ui task only: last draw() result (logged on change)

// Resets the ST7262 before the transfer starts, as in the Waveshare Arduino examples (ESP32_Display_Panel,
// BOARD_WAVESHARE_ESP32_S3_TOUCH_LCD_4_3: LCD_PRE_BEGIN).  false when an expander write failed.
bool reset_controller()
{
  if (!ch422g::set(board::kExioLcdReset, false))
  {
    return false;
  }
  vTaskDelay(pdMS_TO_TICKS(kLcdResetPulseMs));
  if (!ch422g::set(board::kExioLcdReset, true))
  {
    return false;
  }
  vTaskDelay(pdMS_TO_TICKS(kLcdResetStartupMs));
  return true;
}

} // namespace

// Initialises the RGB panel with its PSRAM frame and bounce buffers; true when running.
bool init()
{
  if (s_panel.load() != nullptr)
  {
    return true;
  }
  if (s_panel_mu == nullptr)
  {
    s_panel_mu = xSemaphoreCreateMutexStatic(&s_panel_mu_buf);
  }
  if (!reset_controller())
  {
    LOGW(kTag, "LCD reset via CH422G failed - continuing");
  }

  esp_lcd_rgb_panel_config_t cfg_panel = {};
  cfg_panel.clk_src = LCD_CLK_SRC_DEFAULT;
  cfg_panel.timings.pclk_hz = board::kLcdPclkHz;
  cfg_panel.timings.h_res = board::kLcdWidth;
  cfg_panel.timings.v_res = board::kLcdHeight;
  cfg_panel.timings.hsync_pulse_width = board::kLcdHsyncPulse;
  cfg_panel.timings.hsync_back_porch = board::kLcdHsyncBack;
  cfg_panel.timings.hsync_front_porch = board::kLcdHsyncFront;
  cfg_panel.timings.vsync_pulse_width = board::kLcdVsyncPulse;
  cfg_panel.timings.vsync_back_porch = board::kLcdVsyncBack;
  cfg_panel.timings.vsync_front_porch = board::kLcdVsyncFront;
  cfg_panel.timings.flags.pclk_active_neg = board::kLcdPclkActiveNeg ? 1 : 0;
  cfg_panel.data_width = 16;
  cfg_panel.bits_per_pixel = 16;
  cfg_panel.num_fbs = kFrameBufferCount;
  cfg_panel.bounce_buffer_size_px = board::kLcdWidth * cfg::kLcdBounceLines;
  cfg_panel.dma_burst_size = kDmaBurstBytes;
  cfg_panel.hsync_gpio_num = board::kLcdHsync;
  cfg_panel.vsync_gpio_num = board::kLcdVsync;
  cfg_panel.de_gpio_num = board::kLcdDe;
  cfg_panel.pclk_gpio_num = board::kLcdPclk;
  cfg_panel.disp_gpio_num = -1;
  for (int i = 0; i < 16; ++i)
  {
    cfg_panel.data_gpio_nums[i] = board::kLcdData[i];
  }
  cfg_panel.flags.fb_in_psram = 1;

  esp_lcd_panel_handle_t panel = nullptr;
  void *fb = nullptr;
  esp_err_t err = esp_lcd_new_rgb_panel(&cfg_panel, &panel);
  if (err == ESP_OK)
  {
    err = esp_lcd_panel_init(panel);
  }
  if (err == ESP_OK)
  {
    // The call is variadic: one void ** per frame.  Only one pointer is passed and frame_buffer() hands out that
    // one frame, so more frames need an array of pointers here first (Z-866, A1-11).
    static_assert(kFrameBufferCount == 1, "display: one frame pointer is passed and kept");
    err = esp_lcd_rgb_panel_get_frame_buffer(panel, kFrameBufferCount, &fb);
  }
  if (err != ESP_OK)
  {
    LOGE(kTag, "RGB panel init failed: %s", esp_err_to_name(err));
    if (panel != nullptr)
    {
      esp_lcd_panel_del(panel);
    }
    return false;
  }
  s_fb.store(fb);
  s_panel.store(panel);
  const uint64_t frame_clks = static_cast<uint64_t>(kHTotal) * kVTotal;
  const uint32_t fps_x10 = static_cast<uint32_t>((static_cast<uint64_t>(board::kLcdPclkHz) * 10) / frame_clks);
  LOGI(kTag, "RGB panel %lux%lu @ %lu kHz, %lu.%lu Hz, %u frame buffers, bounce %lu lines",
       static_cast<unsigned long>(board::kLcdWidth), static_cast<unsigned long>(board::kLcdHeight),
       static_cast<unsigned long>(board::kLcdPclkHz / 1000), static_cast<unsigned long>(fps_x10 / 10),
       static_cast<unsigned long>(fps_x10 % 10), static_cast<unsigned>(kFrameBufferCount),
       static_cast<unsigned long>(cfg::kLcdBounceLines));
  return true;
}

// True when the panel driver started.
bool ready()
{
  return s_panel.load() != nullptr;
}

// Screen width in pixels.
uint32_t width()
{
  return board::kLcdWidth;
}

// Screen height in pixels.
uint32_t height()
{
  return board::kLcdHeight;
}

// Driver frame `index` (below kFrameBufferCount); nullptr for another index or before init().
void *frame_buffer(uint8_t index)
{
  return index < kFrameBufferCount ? s_fb.load() : nullptr;
}

// Size of one frame in bytes.
size_t frame_buffer_bytes()
{
  return static_cast<size_t>(board::kLcdWidth) * board::kLcdHeight * kBytesPerPixel;
}

// Copies one LVGL area into the shown frame: the driver copies the pixels into its frame and
// writes the cache back; the DMA sends them with the next pass over those lines.
bool draw(int32_t x1, int32_t y1, int32_t x2, int32_t y2, const void *px)
{
  // Read once: shutdown() runs on this (ui) task, so the handle cannot be freed during the call.
  const esp_lcd_panel_handle_t panel = s_panel.load();
  if (panel == nullptr || px == nullptr)
  {
    return false;
  }
  // esp_lcd takes an exclusive end corner.
  const esp_err_t err = esp_lcd_panel_draw_bitmap(panel, static_cast<int>(x1), static_cast<int>(y1),
                                                  static_cast<int>(x2 + 1), static_cast<int>(y2 + 1), px);
  const bool ok = err == ESP_OK;
  // Called for every area: logged only when the result changes.
  if (ok != s_draw_ok)
  {
    s_draw_ok = ok;
    if (ok)
    {
      LOGI(kTag, "area copy recovered");
    }
    else
    {
      LOGW(kTag, "area copy refused: %s", esp_err_to_name(err));
    }
  }
  return ok;
}

// Pixel clock of the panel [Hz]: the last value the driver accepted.
uint32_t pclk_hz()
{
  return s_pclk_hz.load();
}

// Records a new pixel clock in the RGB driver (it switches at the next VSYNC); false without a panel, when the stop
// holds the panel lock or when the driver refuses.  The handle is read under the lock, so shutdown() cannot free it
// meanwhile.
bool set_pclk(uint32_t hz)
{
  const rtos::MutexLock lock(s_panel_mu, pdMS_TO_TICKS(cfg::kDisplayPanelLockWaitMs));
  if (!lock.locked())
  {
    LOGW(kTag, "pixel clock %lu Hz not set: panel lock busy", static_cast<unsigned long>(hz));
    return false;
  }
  const esp_lcd_panel_handle_t panel = s_panel.load();
  if (panel == nullptr)
  {
    return false;
  }
  const esp_err_t err = esp_lcd_rgb_panel_set_pclk(panel, hz);
  if (err != ESP_OK)
  {
    LOGE(kTag, "pixel clock %lu Hz refused: %s", static_cast<unsigned long>(hz), esp_err_to_name(err));
    return false;
  }
  s_pclk_hz.store(hz);
  return true;
}

// Holds or releases LCD_RST (active low) through CH422G; false without a panel or when the write fails.
bool set_panel_reset(bool held)
{
  if (s_panel.load() == nullptr)
  {
    return false;
  }
  if (!ch422g::set(board::kExioLcdReset, !held))
  {
    LOGW(kTag, "LCD reset %s failed", held ? "hold" : "release");
    return false;
  }
  return true;
}

// Switches the backlight through CH422G; false when the expander write fails, logged once per failure episode (the
// power manager retries every second, Z-866, Z-933).  App loop.
bool set_backlight(bool on)
{
  if (!ch422g::set(board::kExioBacklight, on))
  {
    if (!s_backlight_fail_logged.exchange(true))
    {
      LOGW(kTag, "backlight %s failed", on ? "on" : "off");
    }
    return false;
  }
  s_backlight_fail_logged.store(false);
  s_backlight.store(on);
  return true;
}

// Last backlight state that was set successfully.
bool backlight_on()
{
  return s_backlight.load();
}

// Stops the panel for a restart or deep sleep (Z-581): backlight off, then the driver object is deleted, which stops
// the LCD peripheral and its GDMA channel, frees the bounce-buffer interrupt and the frame.  The handle and the frame
// pointer are cleared first, so draw(), set_pclk() and frame_buffer() see no panel.  A failure is logged (the ui task
// runs this, not the shutdown handler; during a restart the line may not reach the output any more).
bool shutdown()
{
  set_backlight(false);
  const rtos::MutexLock lock(s_panel_mu, pdMS_TO_TICKS(cfg::kDisplayPanelLockWaitMs));
  if (!lock.locked())
  {
    return false;
  }
  const esp_lcd_panel_handle_t panel = s_panel.exchange(nullptr);
  if (panel == nullptr)
  {
    return true;
  }
  s_fb.store(nullptr);
  const esp_err_t err = esp_lcd_panel_del(panel);
  if (err != ESP_OK)
  {
    LOGE(kTag, "RGB panel stop failed: %s", esp_err_to_name(err));
    return false;
  }
  return true;
}

// Turns the backlight off and holds the LCD in reset before deep sleep.
void prepare_deep_sleep()
{
  set_backlight(false);
  ch422g::set(board::kExioLcdReset, false);
}

} // namespace display
