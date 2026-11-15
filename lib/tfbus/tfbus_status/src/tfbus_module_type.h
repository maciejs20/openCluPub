#pragma once

// The TF-Bus module type setting (settings_model tfbus_module) as the link sees it (docs/tfbus-spec.md §3.1, §5.5):
// the identity (SEEK and GET_VER bytes, link flavor), the module name of each type and the transmit rule per type
// (a type transmits only when its module model is in the image).
//
// Constants only: any thread.

#include "settings_model.h"
#include "tfbus_identity.h"

namespace tfbus::status
{

// Identity of the type: SMART_PANEL_FM_4 7.0.6, IO_MODULE_DIN_8 2.0.2, DIGITAL_INPUT_MINI_FM 1.1.10; a value outside
// the enum gives the SmartPanel identity (the settings validation refuses such a value).
const link::Identity &identity_of(settings::TfbusModule module) noexcept;

// The module name of the type as Object Manager shows it ("SMART_PANEL_FM_4", "IO_MODULE_DIN_8",
// "DIGITAL_INPUT_MINI_FM"); "?" outside the enum.
const char *module_name(settings::TfbusModule module) noexcept;

// The settings text of the type ("smartpanel", "io_din8", "din_mini"); "?" outside the enum.
const char *module_key(settings::TfbusModule module) noexcept;

// True when the configured type transmits: its module model is in the image (`models`: the types whose model
// library the build compiled, from the board's TfbusSpec::module_types and features.py).  A type without a model
// only listens (no bench mode, A-123 not approved); a value outside the enum never transmits.
bool transmits(settings::TfbusModule module, const settings::TfbusChoices &models) noexcept;

}  // namespace tfbus::status
