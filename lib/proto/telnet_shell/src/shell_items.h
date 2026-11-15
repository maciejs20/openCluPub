#pragma once

// Which Lua objects of a script are TF-Bus items for `lsmod` and with which item type: the switch of the object
// constructor in the CLU 5.13.02 dump (dump:270500..270860, code 0x96a3c..0x96f64) calls TFBus_AddItem or
// lBaseClass_addItem with a fixed TFB_ITYPE for each Lua class of a module element.  Classes that create no
// TF-Bus item (timers, PID, calendars, 1-Wire sensors, DALI gears, Z-Wave devices, ...) are not items.  Pure
// function, any thread.

#include <cstdint>

namespace telnetshell
{

// Item type and index of an element of Lua class `class_id` with element number `number`: false when the class
// creates no TF-Bus item.  The sensor classes pass their class number as the index (the CLU calls
// TFBus_AddItem(module, (uint_8)type, ...), marked "sic!" in the source).
bool tfbus_item(int class_id, std::uint8_t number, std::uint8_t &lua_type, std::uint8_t &index);

} // namespace telnetshell
