// The TF-Bus module type setting as the link sees it (tfbus_module_type.h): one table row per type, the transmit
// rule per type.
#include "tfbus_module_type.h"

namespace tfbus::status
{

namespace
{

// One module type: setting value, identity, Object Manager name and settings text.
struct TypeRow
{
  settings::TfbusModule module;
  const link::Identity *identity;
  const char *name;
  const char *key;
};

// Every module type of the tfbus image.
constexpr TypeRow kTypes[] = {
    {settings::TfbusModule::SmartPanel, &link::kIdentitySmartPanel, "SMART_PANEL_FM_4",
     settings::kTfbusModuleSmartPanel},
    {settings::TfbusModule::Io8, &link::kIdentityIo8, "IO_MODULE_DIN_8", settings::kTfbusModuleIo8},
    {settings::TfbusModule::DinMini, &link::kIdentityMini, "DIGITAL_INPUT_MINI_FM", settings::kTfbusModuleDinMini},
};

// The row of the type, nullptr outside the enum.
const TypeRow *row_of(settings::TfbusModule module) noexcept
{
  for (const TypeRow &row : kTypes)
  {
    if (row.module == module)
    {
      return &row;
    }
  }
  return nullptr;
}

}  // namespace

// The identity of the row; SmartPanel for an unknown value.
const link::Identity &identity_of(settings::TfbusModule module) noexcept
{
  const TypeRow *row = row_of(module);
  return row != nullptr ? *row->identity : link::kIdentitySmartPanel;
}

// The Object Manager name of the row; "?" for an unknown value.
const char *module_name(settings::TfbusModule module) noexcept
{
  const TypeRow *row = row_of(module);
  return row != nullptr ? row->name : "?";
}

// The settings text of the row; "?" for an unknown value.
const char *module_key(settings::TfbusModule module) noexcept
{
  const TypeRow *row = row_of(module);
  return row != nullptr ? row->key : "?";
}

// The model flag of the type.
bool transmits(settings::TfbusModule module, const settings::TfbusChoices &models) noexcept
{
  switch (module)
  {
  case settings::TfbusModule::SmartPanel:
    return models.smartpanel;
  case settings::TfbusModule::Io8:
    return models.io_din8;
  case settings::TfbusModule::DinMini:
    return models.din_mini;
  }
  return false;
}

}  // namespace tfbus::status
