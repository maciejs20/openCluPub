// TF-Bus item table of `lsmod` (see shell_items.h).  Pure logic, tested natively (test_telnet_shell_cmds).

#include "shell_items.h"

namespace telnetshell
{
namespace
{

// One row of the constructor switch: Lua class, TFB_ITYPE passed in R2, and whether the index is the class.
struct ItemRow
{
  std::uint8_t class_id;
  std::uint8_t lua_type;
  bool index_is_class;
};

// Rows in the order of the switch (dump 0x96a3c..0x96bac); the TFB_ITYPE values are the MOVS R2 constants of the
// case blocks.
constexpr ItemRow kItems[] = {
    {0x03, 0x00, false}, // DIN, lDinClass_Isr
    {0x04, 0x01, false}, // DOUT, lDoutClass_Isr
    {0x05, 0x02, false}, // DIMM, lDimmClass_Isr
    {0x07, 0x03, false}, // keyboard, lButtClass_Isr
    {0x09, 0x04, false}, // LED RGB, lLedRGBClass_Isr
    {0x0a, 0x05, false}, // GSM, lGsmClass_Isr
    {0x0b, 0x07, false}, // roller, lRollerClass_Isr
    {0x0c, 0x08, false}, // analog in, lAnalogINClass_Isr
    {0x0d, 0x08, false}, // analog out, lAnalogOUTClass_Isr
    {0x13, 0x15, false}, // panel page, l_page_isr
    {0x14, 0x14, true},  // sensor, lSensClass_Isr
    {0x15, 0x14, true},  // sensor, lSensClass_Isr
    {0x16, 0x14, true},  // sensor, lSensClass_Isr
    {0x18, 0x07, false}, // roller 2, l_roller_2_isr
    {0x1a, 0x01, false}, // light output, l_dout_light_isr
    {0x1b, 0x1b, false}, // DALI master, l_dali_master_isr
    {0x1d, 0x15, false}, // panel, l_panel_isr
    {0x1e, 0x03, false}, // keyboard, lButtClass_Isr
    {0x21, 0x29, false}, // RS232, l_rs232_isr
    {0x22, 0x14, true},  // sensor, lSensClass_Isr
    {0x24, 0x14, true},  // sensor, lSensClass_Isr
    {0x25, 0x14, true},  // sensor, lSensClass_Isr
    {0x26, 0x0b, false}, // IR controller, l_ir_controller_isr
    {0x29, 0x14, true},  // sensor, lSensClass_Isr
    {0x2a, 0x0c, false}, // light sensor, l_light_sens_isr
    {0x2d, 0x02, false}, // DIMM v3, lDimmClass_v3_Isr
};

} // namespace

// Looks the class up in the switch rows.
bool tfbus_item(int class_id, std::uint8_t number, std::uint8_t &lua_type, std::uint8_t &index)
{
  for (const ItemRow &row : kItems)
  {
    if (row.class_id == class_id)
    {
      lua_type = row.lua_type;
      index = row.index_is_class ? row.class_id : number;
      return true;
    }
  }
  return false;
}

} // namespace telnetshell
