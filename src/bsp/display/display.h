#pragma once

// RGB display 4.3" 800x480 (ST7262, RGB565 interface) and its backlight.
//
// One panel frame in PSRAM (PARTIAL render, Z-200; the only render path since 0.2.17): draw() copies each LVGL
// area into the shown frame at once (no vsync wait, tearing inside the changed area possible by design).
// The DMA reads the frame through two bounce buffers in SRAM (cfg::kLcdBounceLines) - the condition for a
// stable image under PSRAM load (Wi-Fi, LVGL).  The effective SDK configuration does not set
// CONFIG_LCD_RGB_RESTART_IN_VSYNC, so after flash operations (NVS write, OTA) the driver does not restart the
// transfer at VSYNC (Z-150; behaviour accepted by the operator 2026-10-12 without a board check).
//
// At start the ST7262 reset pulse goes through CH422G as in the vendor's Arduino examples (10 ms low, 100 ms
// to start); before deep sleep prepare_deep_sleep() holds the reset.
//
// Before a restart or deep sleep the ui task stops the panel with shutdown() (Z-581): the LCD DMA and the bounce-buffer
// interrupt (not IRAM-safe in this SDK, it copies PSRAM -> SRAM on every bounce end) must not run while
// esp_restart_noos() stalls the other core and disables the caches.
//
// frame_buffer() (writing), draw() and shutdown() from the ui task only.

#include <esp_lcd_types.h>

#include <cstddef>
#include <cstdint>

#include "app/app_config.h"
#include "bsp/board.h"

namespace display
{

// Starts the RGB panel (reset, driver, one frame); true when running.  Setup only.
bool init();
// true when the panel driver started.  Any task.
bool ready();

// Screen size in pixels.  Any task.
uint32_t width();
uint32_t height();

// RGB565 frames allocated by the driver (index 0..kFrameBufferCount-1); nullptr when the panel does not run
// or the index is out of range.  frame_buffer_bytes() = size of one frame.  Any task.
constexpr uint8_t kFrameBufferCount = 1;
void *frame_buffer(uint8_t index);
size_t frame_buffer_bytes();

// Copies the RGB565 pixels `px` of the inclusive rectangle (x1,y1)-(x2,y2) into the shown
// frame at once (no vsync wait).  false: no panel or the driver refused (the area stays as it was).  Ui task.
bool draw(int32_t x1, int32_t y1, int32_t x2, int32_t y2, const void *px);

// Pixel clock of the panel [Hz]: the last value accepted by the driver (board::kLcdPclkHz at start,
// cfg::kScreenOffPclkHz while the screen is off).  The driver switches at the next VSYNC, so for at
// most one frame the stream may still run at the previous clock.  Any task.
uint32_t pclk_hz();

// Pixel clock while the screen is off.
constexpr uint32_t kScreenOffPclkHz = cfg::kScreenOffPclkHz;

// Asks the RGB driver for a new pixel clock (applied at the next VSYNC).  false: no panel, or the driver
// refused (logged with esp_err_to_name).  App loop only (power manager).
bool set_pclk(uint32_t hz);

// Holds (true) or releases (false) the ST7262 reset line (CH422G EXIO3).  The RGB stream keeps running.
// After a release the controller needs cfg::kScreenWakeSettleMs to start.  false: no panel, or the
// expander write failed (logged).  App loop only (power manager).
bool set_panel_reset(bool held);

// Backlight (CH422G EXIO2).  Without the backlight the panel still shows the frame - only the backlight
// converter is switched.  set_backlight: false when the expander write failed; backlight_on: last state set.
// Any task.
bool set_backlight(bool on);
bool backlight_on();

// Stops the panel for a restart or deep sleep: backlight off, driver deleted (LCD peripheral, GDMA and its
// interrupt stopped, frame freed); afterwards ready() is false, draw()/set_pclk() do nothing and frame_buffer() is
// nullptr.  Waits up to cfg::kDisplayPanelLockWaitMs for a running set_pclk().  true: stopped (or never started);
// false: lock busy or the driver refused (logged).  Ui task only.
bool shutdown();

// Before deep sleep: backlight off, ST7262 in reset (lowest draw; CH422G keeps the lines during sleep).
// App loop only.
void prepare_deep_sleep();

} // namespace display
