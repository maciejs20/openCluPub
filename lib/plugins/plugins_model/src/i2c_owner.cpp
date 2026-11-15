// Owner of an I2C address on the board bus (see i2c_owner.h): a plugin range or a board device. Pure logic, tested
// natively.

#include "i2c_owner.h"

namespace board_model
{

// Returns who owns `addr`: the first plugin range that holds it, otherwise the first board range, otherwise nobody.
I2cOwner i2c_address_owner(
    uint8_t addr,
    const I2cRange *board_ranges, uint8_t board_count,
    const I2cRange *plugin_ranges, uint8_t plugin_count)
{
  // Plugins first (they win over the board: a plugin holds an assignment; a conflict
  // is shown by other means).
  if (plugin_ranges != nullptr)
  {
    for (uint8_t i = 0; i < plugin_count; ++i)
    {
      if (addr >= plugin_ranges[i].first && addr <= plugin_ranges[i].last)
      {
        return { I2cOwnerKind::Plugin, plugin_ranges[i].owner };
      }
    }
  }
  // Then the board chips.
  if (board_ranges != nullptr)
  {
    for (uint8_t i = 0; i < board_count; ++i)
    {
      if (addr >= board_ranges[i].first && addr <= board_ranges[i].last)
      {
        return { I2cOwnerKind::Board, board_ranges[i].owner };
      }
    }
  }
  return { I2cOwnerKind::Unknown, nullptr };
}

} // namespace board_model
