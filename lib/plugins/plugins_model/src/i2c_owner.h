#pragma once

// Owner of an I2C address on the board bus.
// Pure function (no hardware): from the board range table and the addresses assigned to plugins
// it tells who owns a given address.
//
// Callable from any thread (logic only, no I/O).

#include "board_types.h"

#include <cstdint>

namespace board_model
{

enum class I2cOwnerKind : uint8_t
{
  Unknown = 0, // unknown device: a candidate for binding by a plugin
  Board,       // a board chip (from kI2cBoardDevices)
  Plugin,      // a plugin (address assigned to the plugin)
};

struct I2cOwner
{
  I2cOwnerKind kind = I2cOwnerKind::Unknown;
  const char *name = nullptr; // Board: name from I2cRange; Plugin: plugin id; Unknown: nullptr
};

// Returns the owner of the address from the board range table.
// The caller passes the board range table and optional plugin ranges.
// `board_ranges` - kI2cBoardDevices, `board_count` - kI2cBoardDeviceCount.
I2cOwner i2c_address_owner(
    uint8_t addr,
    const I2cRange *board_ranges, uint8_t board_count,
    const I2cRange *plugin_ranges = nullptr, uint8_t plugin_count = 0);

} // namespace board_model
