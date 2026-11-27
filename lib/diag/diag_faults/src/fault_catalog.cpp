// Runtime helpers of the fault catalogue (fault_catalog.h): the need names. Pure: any task.

#include "fault_catalog.h"

namespace faults
{

// Name of `need` for the catalogue table; "?" outside the enum.
const char *need_name(Need need)
{
  static constexpr const char *kNames[] = { "always",   "psram",       "ethernet", "portal",  "display",
                                            "touch",    "assets",      "assets+display", "display+smartpanel",
                                            "rtc",      "oled_service", "clu",     "lua",     "lite",
                                            "adc_value", "i2c_expander", "mqtt",   "mqtt_tls", "mqtt+clu", "onewire",
                                            "rs485",    "modbus",      "tfbus",    "tfbus+smartpanel", "clu+rs485",
                                            "gate_alarm" };
  const auto i = static_cast<std::size_t>(need);
  return i < std::size(kNames) ? kNames[i] : "?";
}

} // namespace faults
