#pragma once

// Text of an I2C scan result for the log: the answering addresses as " 0xNN" items, split into
// chunks that each fit one log line, so the full list is logged whatever the count (Z-19).
// Pure logic; callable from any task.

#include <cstddef>
#include <cstdint>

namespace board_model
{

// Characters of one " 0xNN" item.
constexpr std::size_t kI2cAddrItemChars = 5;

// Counts the set bits of `found` (bit addr % 8 of found[addr / 8]) from `first` to `last`.
std::size_t count_i2c_addrs(const uint8_t *found, uint8_t first, uint8_t last);

// Writes the answering addresses from `next` to `last` as " 0xNN" items into `out` (`cap` bytes
// with the NUL) while whole items fit.  Moves `next` past the last address written or checked;
// `next` > `last` means the list is finished.  Returns the number of items written (0 with an
// empty `out` when no address is left or `cap` holds no item).
std::size_t format_i2c_addr_chunk(const uint8_t *found, unsigned &next, uint8_t last, char *out, std::size_t cap);

} // namespace board_model
