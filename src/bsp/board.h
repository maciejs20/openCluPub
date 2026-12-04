#pragma once

// Board selection and the bsp constants derived from the board spec.  The spec comes from
// src/bsp/boards/board_select.h (build flags OPENCLU_BOARD / OPENCLU_VARIANT); GPIO numbers live only in
// src/bsp/boards/<board>/board_spec.h, and every pin constant here comes from its table through
// pin_of() / free_pin_with_cap(), so a new board only fills in its spec.
//
// Only constants: include from any task.

#include "boards/board_select.h"
#include "board_lookup.h"
#include "board_memory.h"

#include <array>
#include <cstdint>

namespace board
{

// --- Board spec chosen by the build ---
inline constexpr const board_model::BoardSpec &kSpec = board_select::kSpec;
inline constexpr const board_model::Variant &kVariant = board_select::kVariant;
// Firmware class of the build (the variant's firmware): its features, limits, module families and module set.
inline constexpr const board_model::ClassSpec &kClass = board_select::kClass;
inline constexpr const board_model::Features &kFeatures = kClass.features;
inline constexpr const board_model::Limits &kLimits = kClass.limits;
// TF-Bus module families the build compiles (catalogue types allowed in the fixed module set).
inline constexpr const board_model::ModuleTypes &kModuleTypes = kClass.module_types;
// Fixed module set of the class.
inline constexpr const board_model::ModuleSet &kModuleSet = kClass.module_set;
// Task stack sizes, their placement and the Lua C-stack reserve of the board (cfg::kTask* in app_config.h).
inline constexpr const board_model::StackPlan &kStacks = board_select::kStacks;
// Every openClu board has PSRAM (op. 2026-12-01, Z-995): a spec without the psram feature or with a variant without
// PSRAM stops the build here with this message (validate() rule 8 gives the same answer in the native tests).
static_assert(board_model::psram_required_ok(kSpec),
              "openClu needs PSRAM: the board spec must set the psram feature and PSRAM on every variant (Z-995)");
// Memory placement of the board (PSRAM first, stacks, boot step log), from kStacks.
inline constexpr board_model::Placement kPlacement = board_model::placement(kStacks);
// Network choices of the board (uplinks, AP modes): the defaults and validation of net_uplink / ap_mode and the net
// task's uplink decisions.
inline constexpr board_model::NetOffer kNetOffer = board_model::net_offer(kSpec);

// --- I2C (GT911 touch + CH422G expander) ---
constexpr int kI2cSda = board_model::pin_of(kSpec, board_model::Role::I2cSda);
constexpr int kI2cScl = board_model::pin_of(kSpec, board_model::Role::I2cScl);
// True when the spec has a board I2C bus (both pins); false on a board without one (e.g. a bare devkit).
constexpr bool kHasBoardI2c = kI2cSda != 0xFF && kI2cScl != 0xFF;

// Display, touch and expander facts of the board spec (Z-578; absent values on a board without a display).
inline constexpr const board_model::DisplayPlan &kDisplay = board_select::kDisplay;
// GATE ALARM sizes of the board spec (docs/gate-alarm/alarm.md 6.2; every size 0 without a gatealarm class).
inline constexpr const board_model::GateAlarmPlan &kGateAlarm = board_select::kGateAlarm;

// --- GT911 touch ---
constexpr int kTouchInt = board_model::pin_of(kSpec, board_model::Role::TouchInt);
constexpr uint8_t kTouchAddr = kDisplay.touch_addr; // address when INT = 0 during reset
constexpr uint8_t kTouchAddrAlt = kDisplay.touch_addr_alt;

// --- I/O expander (CH422G): EXIO lines (bit number in the output register), from the board spec ---
constexpr uint8_t kExioTouchReset = kDisplay.exio_touch_reset; // TP_RST, active low
constexpr uint8_t kExioBacklight = kDisplay.exio_backlight;    // DISP: backlight converter enable
constexpr uint8_t kExioLcdReset = kDisplay.exio_lcd_reset;     // LCD_RST, active low
constexpr uint8_t kExioSdCs = kDisplay.exio_sd_cs;             // microSD card CS, active low
constexpr uint8_t kExioUsbSel = kDisplay.exio_usb_sel;         // USB / CAN selection

// --- RGB LCD (RGB565, 16 data lines; size from the board spec) ---
constexpr uint32_t kLcdWidth = kDisplay.width;
constexpr uint32_t kLcdHeight = kDisplay.height;
// Pixel clock, porches, sync widths and clock edge from the board spec (Z-866, A1-12; values and why there).
constexpr uint32_t kLcdPclkHz = kDisplay.lcd_pclk_hz;
constexpr uint32_t kLcdHsyncPulse = kDisplay.hsync_pulse;
constexpr uint32_t kLcdHsyncBack = kDisplay.hsync_back;
constexpr uint32_t kLcdHsyncFront = kDisplay.hsync_front;
constexpr uint32_t kLcdVsyncPulse = kDisplay.vsync_pulse;
constexpr uint32_t kLcdVsyncBack = kDisplay.vsync_back;
constexpr uint32_t kLcdVsyncFront = kDisplay.vsync_front;
constexpr bool kLcdPclkActiveNeg = kDisplay.lcd_pclk_active_neg;

constexpr int kLcdHsync = board_model::pin_of(kSpec, board_model::Role::LcdHsync);
constexpr int kLcdVsync = board_model::pin_of(kSpec, board_model::Role::LcdVsync);
constexpr int kLcdDe = board_model::pin_of(kSpec, board_model::Role::LcdDe);
constexpr int kLcdPclk = board_model::pin_of(kSpec, board_model::Role::LcdPclk);
// Data lines D0..D15 (B3..B7, G2..G7, R3..R7) in the order of the table's `line` column.
constexpr std::array<int, 16> kLcdData = [] {
  std::array<int, 16> pins{};
  for (uint8_t line = 0; line < pins.size(); ++line)
  {
    pins[line] = board_model::pin_of(kSpec, board_model::Role::LcdData, line);
  }
  return pins;
}();

// --- UART0 ---
constexpr int kUart0Tx = board_model::pin_of(kSpec, board_model::Role::Uart0Tx);
constexpr int kUart0Rx = board_model::pin_of(kSpec, board_model::Role::Uart0Rx);
// The board has the UART0 console pins (KC868-A2v3: none, GPIO43/44 carry the W5500, Z-792 board note).
constexpr bool kHasUart0 = kUart0Tx != 0xFF && kUart0Rx != 0xFF;
// Log console of the board (core/log): UART0 with the console pins, the native USB-Serial-JTAG port with the
// usb_console feature (KC868-A2v3, operator 2026-10-27, Z-792), none otherwise.
constexpr board_model::Console kConsole = board_model::console_of(kSpec);

// --- RS485 ---
constexpr int kRs485Tx = board_model::pin_of(kSpec, board_model::Role::Rs485Tx);
constexpr int kRs485Rx = board_model::pin_of(kSpec, board_model::Role::Rs485Rx);
// DE (RTS) of the board transceiver; 0xFF when it switches direction by itself (Touch-LCD-4.3).
constexpr int kRs485De = board_model::pin_of(kSpec, board_model::Role::Rs485De);

// --- microSD (SPI): usable only when the "sd" board function is in mode "sd" ---
constexpr int kSdMosi = board_model::pin_of(kSpec, board_model::Role::SdSpi, board_model::kSdLineMosi);
constexpr int kSdSck = board_model::pin_of(kSpec, board_model::Role::SdSpi, board_model::kSdLineSck);
constexpr int kSdMiso = board_model::pin_of(kSpec, board_model::Role::SdSpi, board_model::kSdLineMiso);

// --- Sensor connector: the only free pin with an ADC ("Sensor AD", ADC1_CH5) ---
constexpr int kSensorAdc = board_model::free_pin_with_cap(kSpec, board_model::kCapAin);

} // namespace board
