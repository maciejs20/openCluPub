#pragma once

// Start of the board hardware in the right order and its combined state.
// A failed part does not stop the start: openClu without a screen still
// serves the web page and OTA (state in /api/status and /health/ready).
//
// I2C scan: result snapshot via i2c_scan_snapshot().
// New scan: request_i2c_scan() (atomic), run by the app loop.
// Callable from any task; the snapshot is under a mutex.
//
// Layer exception: bsp reads tuning values cfg:: from app/app_config.h (single tuning source, core section 1;
// used in bsp.cpp, i2c_bus.cpp and display/display.h).

#include "i2c_bus.h"

#include <cstdint>

namespace bsp
{

// Combined state of the board hardware.  The `has_*` flags say whether the board has the I2C bus, the expander and
// the RTC chip (board spec): a part the board does not have is absent, not failed, and the web status leaves it out.
// Display and touch absence follows from board::kFeatures (display.state "none").
struct Status
{
  bool i2c = false;
  bool expander = false;
  bool display = false;
  bool touch = false;
  bool has_i2c = false;      // board I2C bus (I2cSda/I2cScl pins in the spec)
  bool has_expander = false; // CH422G expander (boards with a display)
  // Board RTC (feature `rtc`, Z-776, A-110; core_clock::RtcState, operator 2026-10-23): `rtc` = the chip answered at
  // the last access (boot read, then every write by rtc_store_now()); `rtc_time_valid` = it holds a valid time;
  // `rtc_time_set` = the system time was set from it at boot.
  bool rtc = false;
  bool rtc_time_valid = false;
  bool has_rtc = false;
  bool rtc_time_set = false;
  // SSD1306 service OLED (feature `oled_service`, Z-793): `oled` = the last transfer to it succeeded (the start
  // sequence at boot, then every frame and the final off of the app loop); false when it did not answer at boot.
  bool oled = false;
  bool has_oled = false;
};

// Wynik skanu magistrali I2C (migawka pod muteksem).
struct I2cScanSnapshot
{
  uint8_t found[i2c_bus::kAddrMapBytes] = {}; // bit addr%8 w found[addr/8] = adres odpowiada
  uint32_t seq = 0;         // numer skanu (rośnie monotoniczne)
  uint32_t started_ms = 0;  // millis() przy starcie skanu
  uint32_t duration_ms = 0; // czas trwania skanu [ms]
  bool complete = false;    // false – skan zakończony błędem magistrali
};

// Brings up the parts the board has: board I2C, the SSD1306 service OLED (oled_service feature), CH422G, LCD and GT911
// (the last three only with the display / touch feature); `with_display` = false in safe mode (no LCD and touch).
// Setup only.
Status init(bool with_display);
// Copy of the combined status (any task; `rtc` and `rtc_time_valid` follow the last RTC access, `oled` the last OLED
// transfer).
Status status();

// Writes the system time (UTC) to the board RTC when the board has one and the time is valid (core_clock::storable(),
// at or above core_clock::kMinValidEpoch); true when written.  A time below the bound writes nothing and is logged once
// (Z-782).  No-op (false) without the `rtc` feature.  Any task except an ISR or an SNTP/system callback (one I2C
// transaction under the bus mutex with its timeout); called by the net task after an SNTP sync and by the Grenton task
// after SetDateTime.
bool rtc_store_now();

// Kopią aktualnej migawki skanu I2C (thread-safe).
I2cScanSnapshot i2c_scan_snapshot();

// Żądanie ponownego skanu (atomik – thread-safe). Skan wykona pętla aplikacji.
void request_i2c_scan();

// Wykonuje skan i aktualizuje migawkę. Wolno wołać tylko z pętli aplikacji (rdzeń 1).
// Zwraca true, jeśli skan zaktualizował migawkę (tj. żądanie było).
bool tick_i2c_scan();

// Retries a CH422G expander that failed at start (at most once per cfg::kCh422gRetryMs); after it answers, starts the
// touch controller that needed it.  App loop only.  true when the touch start ran in this call.
bool tick_expander_retry();

// The ui task's touch back-off state (lib/ui/touch_replay TouchFilter): true = the GT911 does not answer, so
// Status::touch reads false until it answers again.  ui task.
void report_touch_failed(bool failed);

} // namespace bsp
