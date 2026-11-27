// SSD1306 service OLED driver (ssd1306.h, Z-793): sends the command and data streams of lib/diag/diag_oled_service_view
// (datasheet start sequence, address window, page-order frame, off sequence) to board::kDisplay.oled_addr over
// i2c_bus.  No decisions here: what to show and when to switch off is the oled_service_view Controller.

#include "bsp/ssd1306/ssd1306.h"

#include <atomic>
#include <cstring>

#include "bsp/board.h"
#include "oled_service_view.h"

namespace ssd1306
{

namespace
{
namespace view = oled_service_view;

// 7-bit address of the panel: the board fact of the display block (Z-793).
constexpr std::uint8_t kAddr = board::kDisplay.oled_addr;
// Data bytes per I2C transfer: half a page, so one transfer (control byte + 64 B) stays below the bus chunk limit
// (120 B, i2c_bus write()) and a page takes two transfers.
constexpr std::size_t kDataChunk = 64;

static_assert(kFrameBytes == view::kFrameBytes, "ssd1306: frame size differs from the screen library");
static_assert(view::kFrameBytes % kDataChunk == 0, "ssd1306: frame not a whole number of data chunks");
static_assert(sizeof view::kInitCommands + 1 <= 120, "ssd1306: start sequence does not fit one transfer");

// True when the board spec reserves `addr` on the board I2C bus (kI2cReserved).
constexpr bool reserved_by_spec(std::uint8_t addr)
{
  for (std::uint8_t i = 0; i < board::kSpec.i2c_reserved_count; ++i)
  {
    if (addr >= board::kSpec.i2c_reserved[i].first && addr <= board::kSpec.i2c_reserved[i].last)
    {
      return true;
    }
  }
  return false;
}
// Built only on a board with the feature and its address (scripts/build/features.py entry oled_service).
static_assert(board::kFeatures.oled_service && kAddr != board_model::kNoDisplayLine,
              "the SSD1306 driver built for a board without the service OLED");
static_assert(reserved_by_spec(kAddr), "the SSD1306 address is not in kI2cReserved of the board spec");

// Result of the last transfer (ok()); written by the setup and app-loop tasks, read by httpd.  File static: SRAM.
std::atomic<bool> s_ok{false};

// Records `r` for ok() and returns it.
i2c_bus::Result note(i2c_bus::Result r)
{
  s_ok.store(r == i2c_bus::Result::Ok);
  return r;
}

// Sends `len` command bytes (at most 119) after the command control byte in one transfer; the bus result.
i2c_bus::Result commands(const std::uint8_t *cmds, std::size_t len)
{
  std::uint8_t frame[1 + sizeof view::kInitCommands] = { view::kControlCommands };
  if (len > sizeof frame - 1)
  {
    return i2c_bus::Result::Error;
  }
  std::memcpy(frame + 1, cmds, len);
  return i2c_bus::write(kAddr, frame, len + 1);
}

// Sets the full-frame address window and writes kFrameBytes from `frame` (nullptr: zeros) in kDataChunk transfers;
// stops at the first failure.
i2c_bus::Result write_frame(const std::uint8_t *frame)
{
  i2c_bus::Result r = commands(view::kAddressWindow, sizeof view::kAddressWindow);
  std::uint8_t chunk[1 + kDataChunk] = { view::kControlData };
  for (std::size_t at = 0; r == i2c_bus::Result::Ok && at < kFrameBytes; at += kDataChunk)
  {
    if (frame != nullptr)
    {
      std::memcpy(chunk + 1, frame + at, kDataChunk);
    }
    r = i2c_bus::write(kAddr, chunk, sizeof chunk);
  }
  return r;
}
} // namespace

// See ssd1306.h.  Start sequence (presence check), blank frame, display on.
i2c_bus::Result init()
{
  i2c_bus::Result r = commands(view::kInitCommands, sizeof view::kInitCommands);
  if (r == i2c_bus::Result::Ok)
  {
    r = write_frame(nullptr);
  }
  if (r == i2c_bus::Result::Ok)
  {
    r = commands(&view::kCmdDisplayOn, 1);
  }
  return note(r);
}

// See ssd1306.h.
i2c_bus::Result draw(const std::uint8_t *frame)
{
  return note(write_frame(frame));
}

// See ssd1306.h.
i2c_bus::Result off()
{
  return note(commands(view::kOffCommands, sizeof view::kOffCommands));
}

// See ssd1306.h.
bool ok()
{
  return s_ok.load();
}

} // namespace ssd1306
