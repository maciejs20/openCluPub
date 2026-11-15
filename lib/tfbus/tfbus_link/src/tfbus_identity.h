#pragma once

// Identity of the TF-Bus module type the panel imitates (docs/tfbus-spec.md §3.1): the bytes of the SEEK reply
// (hwType, fwType, fwApiVer) and of the GET_VER reply (firmware version, optional hardware version), with the values
// of the three types of the tfbus image.
//
// Constants only: any thread.

#include <cstdint>

#include "tfbus_codes.h"

namespace tfbus::link
{

// Type identity and link flavor of one module type.
struct Identity
{
  uint8_t hw_type;
  uint8_t fw_type;
  uint8_t fw_api_ver;
  uint8_t ver[3];
  bool has_hw_ver;
  uint8_t hw_ver;
  Flavor flavor;
};

// IO_MODULE_DIN_8 2.0.2: GET_VER `AA 00 04 02 00 02 AE` (capture, docs/tf-bus/README.md).
inline constexpr Identity kIdentityIo8{0x1E, 0x02, 0x02, {0x02, 0x00, 0x02}, false, 0, Flavor::Io8};
// DIGITAL_INPUT_MINI_FM 1.1.10, hwVer 2: GET_VER `AA 00 05 01 01 0A 02 A7` (capture, spec Q15).
inline constexpr Identity kIdentityMini{0x37, 0x02, 0x01, {0x01, 0x01, 0x0A}, true, 2, Flavor::Dfm};
// SMART_PANEL_FM_4 7.0.6: GET_VER `AA 00 04 07 00 06 AF` (SP `tfb_reqf9_get_ver` 0xd714, spec Q12).
inline constexpr Identity kIdentitySmartPanel{0x03, 0x03, 0x07, {0x07, 0x00, 0x06}, false, 0, Flavor::SmartPanel};

}  // namespace tfbus::link
