// I2C scan result as log text in chunks of whole " 0xNN" items; see i2c_addr_list.h.

#include "i2c_addr_list.h"

#include <cstdio>

namespace board_model
{
namespace
{

// True when bit `addr` is set in the address map.
bool is_set(const uint8_t *found, unsigned addr)
{
  return (found[addr / 8] & (1u << (addr % 8))) != 0;
}

} // namespace

// Plain count over the inclusive range.
std::size_t count_i2c_addrs(const uint8_t *found, uint8_t first, uint8_t last)
{
  std::size_t n = 0;
  for (unsigned addr = first; addr <= last; ++addr)
  {
    if (is_set(found, addr))
    {
      ++n;
    }
  }
  return n;
}

// Stops before an item that would not fit, leaving `next` on that address for the next chunk.
std::size_t format_i2c_addr_chunk(const uint8_t *found, unsigned &next, uint8_t last, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return 0;
  }
  out[0] = '\0';
  std::size_t used = 0;
  std::size_t items = 0;
  for (; next <= last; ++next)
  {
    if (!is_set(found, next))
    {
      continue;
    }
    if (used + kI2cAddrItemChars + 1 > cap)
    {
      break;
    }
    std::snprintf(out + used, cap - used, " 0x%02X", next);
    used += kI2cAddrItemChars;
    ++items;
  }
  return items;
}

} // namespace board_model
