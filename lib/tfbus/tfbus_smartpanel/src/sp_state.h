#pragma once

// Internal state of the SMART_PANEL_FM_4 7.0.6-2345 module model (lib/tfbus/tfbus_smartpanel, tfbus_smartpanel.h):
// the module's RAM tables (configuration, keys, LEDs, pages, status blocks, free-draw queue, link supervision,
// DistributedLogic, sensors) as plain structs, the soft timer of the module and the module facts (times, sizes,
// defaults) with their source.  Addresses and function names cite docs/non-free/smartpanel-firmware/code/*.c (read
// only, behaviour described in own words).
//
// Plain value types, no heap: owned by one Model, used from the owner's thread only.

#include <array>
#include <cstddef>
#include <cstdint>

namespace tfbus::smartpanel::detail
{

// --- Module facts ------------------------------------------------------------------------------------------------

// Boot after a reset (power-on, RESET 0x07, the restart on the CLU's return): the module is silent until its first
// tick kBootMs later (hardware reset and bootloader; the bootloader is not in the image), then answers the bus from
// its UART interrupt while `ui_task` 0x7464 blocks the main loop in `sys_boot_sd_check` 0x61ec (SD mount and
// update-file check) for kBootSdMs more before it starts the 1000 ms logo timer.  Derived from the house bus capture
// (Z-817): the SEEK reply of the OM discovery (1225.733 s, reply start 313.0 ms after it, slot 31 of
// `tfb_req08_seek` for SN 250006139) puts tick 0 at 4–5, 84–85 or 164–165 ms after the RESET (hipoteza: 5, the
// shortest); the "page shown" polls of the two restarts put tick 0 + the SD check at 400–824 ms after the RESET
// (V42: 400.2–867.3, V41: 358.7–824.3); kBootMs + kBootSdMs = 612 ms is the middle of that range.
constexpr uint32_t kBootMs = 5;
constexpr uint32_t kBootSdMs = 607;
// Main-loop step of `link_poll` 0x8a8a (sys_elapsed(last, 100): a step every 101 ms).
constexpr uint32_t kLinkPollMs = 100;
// NO CLU after more than this without contact (`link_poll`, sys_elapsed(contact, 5000)).
constexpr uint32_t kNoCluMs = 5000;
// DistributedLogic hold threshold (`dl_track_key` 0x89f6 / `link_poll`, sys_elapsed(press, 200)).
constexpr uint32_t kDlHoldMs = 200;
// Boot screens of `ui_task` 0x7464: logo 1000 ms, version 2000 ms; the "WiFi connected" status screen 2000 ms.
constexpr uint32_t kLogoMs = 1000;
constexpr uint32_t kVersionMs = 2000;
constexpr uint32_t kStatusShownMs = 2000;
// Configuration wait of `ui_task`: 11 steps of 1000 ms (counter 0x2000187f < 11).
constexpr uint32_t kConfigWaitStepMs = 1000;
constexpr uint8_t kConfigWaitSteps = 11;
// Page name / gesture hint (`page_set_state` 2: 500 ms; `gest_on_event` 0x8004: 500 ms).
constexpr uint32_t kHintMs = 500;
// FreeDraw window (`page_set_state` 3 and 6: 2000 ms).
constexpr uint32_t kFreeDrawWindowMs = 2000;
// Crossed "CLU" toggle (`ui_task` blink timer, `therm_thread` redraw timer: 1000 ms).
constexpr uint32_t kNoCluBlinkMs = 1000;
// Sensor sampling step (`io_init` 0x87ac / `io_task` 0x8454: ADC timer 100 ms) and its defaults (period 1000 ms,
// threshold 1).
constexpr uint32_t kAdcStepMs = 100;
constexpr uint32_t kSensorDefaultPeriodMs = 1000;
constexpr uint16_t kSensorDefaultThreshold = 1;
// ShowOK / ShowError blink (`led_blink_thread` 0xb014: a phase when more than 80 ms passed, end after phase 14).
constexpr uint32_t kBlinkPhaseMs = 80;
constexpr uint8_t kBlinkLastPhase = 14;
// Proximity measurement pacing (`io_task`: 6 ms after a measurement, 500 ms after a touch) and the
// ProximityValue report threshold (|delta| >= 11).
constexpr uint32_t kProxNextMs = 6;
constexpr uint32_t kProxAfterTouchMs = 500;
constexpr int kProxReportDelta = 11;
// Thermostat NO CLU redraw (`therm_thread`: redraw timer 1000 ms while the link is lost).
constexpr uint32_t kThermNoCluRedrawMs = 1000;

// Table sizes (`cfg_get_buttons` 0x6b26: 16 x 0x27; `cfg_get_gesture_icons`: 4 x 10; `cfg_get_pages`: 4 x 0x8a,
// objects at +0x12 + (q-1) x 0x1e).
constexpr int kButtons = 16;
constexpr int kPages = 4;
constexpr int kObjects = 4;
constexpr int kQuarters = 4;
constexpr std::size_t kLabelField = 16;   // Label at +0, strncpy 15 (`btn_set_label` 0x80ca)
constexpr std::size_t kIconField = 10;    // IconA +0x10 / IconB +0x1a, strncpy 9 (`btn_set_icon_a/b`)
constexpr std::size_t kLabelCopy = 15;
constexpr std::size_t kIconCopy = 9;
constexpr std::size_t kPageNameField = 17;  // page +1 .. +0x11, strncpy 15 (`page_set_obj` field 1)
constexpr std::size_t kObjNameField = 16;   // object +1 .. +0x10, strncpy 15 (field 4)
constexpr std::size_t kObjIconField = 10;   // object +0x11 .. +0x1a, strncpy 9 (field 6)
constexpr std::size_t kNetTextLen = 20;     // `disp_set_status_screen` 0x8180: 20 bytes + 0

// Status blocks (`tfbus.c`: A 0x20001709, B 0x20001716, C 0x20001723, 13 bytes each).
constexpr std::size_t kBlockLen = 13;
// Free-draw queue (`fdraw_queue_init` 0xae78: 16 entries of 20 bytes).
constexpr int kFdrawSlots = 16;
constexpr std::size_t kFdrawOpLen = 20;

// Page types (PANEL_PAGE PageType; 4 = not configured, `page_init` 0xb2dc).
constexpr uint8_t kPageInactive = 0;
constexpr uint8_t kPageButtons = 1;
constexpr uint8_t kPageThermostat = 2;
constexpr uint8_t kPageFreeDraw = 3;
constexpr uint8_t kPageUnset = 4;

// Page display states of `page_set_state` 0xb410 (g_ui +0xc0): 0 left, 2 hint, 3 drawing (FreeDraw window),
// 4 FreeDraw page entered, 5 FreeDraw time-out without CLU, 6 shown, 7 DisplayContent received.
constexpr uint8_t kStateLeft = 0;
constexpr uint8_t kStateHint = 2;
constexpr uint8_t kStateDrawing = 3;
constexpr uint8_t kStateFreeDraw = 4;
constexpr uint8_t kStateTimeout = 5;
constexpr uint8_t kStateShown = 6;
constexpr uint8_t kStateContent = 7;

// Status screen mode of 0x31 sub 0x1D (`disp_set_status_screen`; g_net_state 0x2000152c).
constexpr uint8_t kNetNone = 0;
constexpr uint8_t kNetConnecting = 1;
constexpr uint8_t kNetApA = 2;
constexpr uint8_t kNetApB = 3;
constexpr uint8_t kNetConnected = 4;
constexpr uint8_t kNetEmergency = 8;
constexpr uint8_t kNetFreeDrawAny = 9;

// --- Soft timer --------------------------------------------------------------------------------------------------

// The module's soft timer (`tmr_start` 0xa2e8: start = now, period = ms + 1; `tmr_expired` 0xa2c8: armed and
// now - start > period, so it fires ms + 2 after the start; `tmr_stop` 0xa2fa: period 0; `tmr_restart` 0xa300:
// start = now).  A period that wraps to 0 (ms = 0xFFFFFFFF) leaves the timer stopped, as in the module.
struct SoftTimer
{
  uint32_t start = 0;
  uint32_t period = 0;

  // Starts the timer for `ms` at `now`.
  void start_ms(uint32_t now, uint32_t ms) noexcept
  {
    start = now;
    period = ms + 1;
  }
  // Disarms the timer.
  void stop() noexcept { period = 0; }
  // Restarts the time, keeps the period.
  void restart(uint32_t now) noexcept { start = now; }
  // True while armed.
  bool armed() const noexcept { return period != 0; }
  // True when armed and expired at `now`.
  bool expired(uint32_t now) const noexcept { return period != 0 && now - start > period; }
  // Milliseconds until expired() turns true (0 when it is already); UINT32_MAX when disarmed.
  uint32_t ms_left(uint32_t now) const noexcept
  {
    if (period == 0)
    {
      return UINT32_MAX;
    }
    const uint32_t elapsed = now - start;
    return elapsed > period ? 0 : period + 1 - elapsed;
  }
};

// --- Configuration (`cfg_set_defaults` 0x6a58, 0x200005a0..0x200005ac) -------------------------------------------

// PANEL settings the CLU sends with 0x31 (defaults restored at boot and at NO CLU, Calibration excluded).
struct PanelConfig
{
  uint32_t proximity_timeout_ms = 5000;  // 0x200005a0, sub 0x02
  uint8_t proximity_sens = 8;            // 0x200005a4, sub 0x01
  uint8_t buzzer_value = 1;              // 0x200005a5, sub 0x0C
  uint8_t gesture_mode = 2;              // 0x200005a6, sub 0x0D
  uint8_t gesture_sens = 2;              // 0x200005a7, sub 0x0E
  uint8_t buttons_led_mode = 1;          // 0x200005a8, sub 0x14
  uint8_t gesture_display_mode = 0;      // 0x200005a9, sub 0x16
  uint8_t page_display_mode = 1;         // 0x200005aa, sub 0x11
  uint8_t page_control_mode = 1;         // 0x200005ab, sub 0x15
  int8_t calibration = 0;                // 0x200005ac, sub 0x1C (not touched by cfg_set_defaults)
};

// --- Buttons, pages ----------------------------------------------------------------------------------------------

// One PANEL_BUTTON entry (`g_buttons` 0x200000e0, 0x27 bytes): Label +0, IconA +0x10, IconB +0x1a, value +0x24,
// mode +0x25, stored LED code +0x26 (`btn_set_led_mask` 0x7260).  The decompiled names of the +0x24/+0x25
// accessors are swapped (`btn_set_value` writes +0x25 with the mode of 0x17); the fields here carry the meaning.
struct Button
{
  std::array<char, kLabelField> label{};
  std::array<char, kIconField> icon_a{};
  std::array<char, kIconField> icon_b{};
  uint8_t value = 0;
  uint8_t mode = 0;
  uint8_t led_code = 0;
};

// One object of a page (page +0x12 + (q-1) x 0x1e): button id +0, name +1, custom icon +0x11, DL group +0x1c.
struct PageObject
{
  uint8_t id = 0;
  std::array<char, kObjNameField> name{};
  std::array<char, kObjIconField> icon{};
  uint16_t dl_group = 0;
};

// One PANEL_PAGE entry (`g_pages` 0x20000378, 0x8a bytes): type +0, name +1, 4 objects.
struct Page
{
  uint8_t type = 0;
  std::array<char, kPageNameField> name{};
  std::array<PageObject, kObjects> obj{};
};

// --- Touch keys and LEDs -----------------------------------------------------------------------------------------

// Touch key of a quarter (`g_key` 0x20001838, 3 bytes each): mode (0 momentary, 1 bistable, 2 locked), value
// (0/1, 2 while locked, 3 after leaving locked), press-edge flag of a bistable key.
struct TouchKey
{
  uint8_t mode = 0;
  uint8_t value = 0;
  bool edge = false;
};

// LED of a quarter (`g_led_mode` 0x20001670 + q x 0x20 with its blink thread): mode bits (1 ShowOK blink, 2 colour 3
// steady, 4 colour 2 steady, 8 ShowError blink), blink phase counter and time, thread state, and the pin state
// (`led_pin_set_state` 0xe1cc: 0 off, 1 dim, 2 colour 2, 3 colour 3).
struct QuarterLed
{
  uint8_t mode = 0;
  uint8_t blink_cnt = 0;
  uint32_t blink_ms = 0;
  bool blinking = false;  // thread state 0x52 (between phases); false = 0 / 0x5a (waiting for a blink bit)
  uint8_t out = 0;
};

// --- Link supervision and DistributedLogic (`g_link` 0x20001734, 0x54 bytes) -------------------------------------

// DistributedLogic record of a quarter (16 bytes at 0x20001740 + q x 0x10): group, value, pending, press time, held.
struct DlQuarter
{
  uint16_t group = 0;
  uint8_t value = 0;
  bool pending = false;
  uint32_t press_ms = 0;
  bool held = false;
};

// --- Sensors (`io_task`, 0x20001608 temperature / 0x2000161c light) ----------------------------------------------

// Averaging and report state of one sensor: period (ms), accumulated time, threshold, last reported value, sum and
// count of the samples of the running period.
struct Sensor
{
  uint32_t period_ms = kSensorDefaultPeriodMs;
  uint32_t acc_ms = 0;
  uint16_t threshold = kSensorDefaultThreshold;
  int16_t last = 0;
  int32_t sum = 0;
  uint16_t count = 0;
};

// --- Free-draw queue (`g_fdraw_queue` 0x20001308) ----------------------------------------------------------------

// Ring of 16 ops of 20 bytes (byte 0 op, then the arguments of the 0x31 sub-command).
struct FdrawQueue
{
  std::array<std::array<uint8_t, kFdrawOpLen>, kFdrawSlots> op{};
  uint8_t head = 0;
  uint8_t count = 0;
};

}  // namespace tfbus::smartpanel::detail
