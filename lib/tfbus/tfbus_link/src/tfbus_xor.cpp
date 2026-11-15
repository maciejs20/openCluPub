// TF-Bus frame check byte (tfbus_xor.h): XOR of the bytes of a frame.
#include "tfbus_xor.h"

namespace tfbus::link
{

// XOR of n bytes; any thread.
uint8_t xor_of(const uint8_t *data, std::size_t n) noexcept
{
  uint8_t acc = 0;
  for (std::size_t i = 0; i < n; ++i)
  {
    acc = static_cast<uint8_t>(acc ^ data[i]);
  }
  return acc;
}

// Checks the last byte against the XOR of the others; any thread.
bool xor_ok(const uint8_t *data, std::size_t len) noexcept
{
  if (len == 0)
  {
    return false;
  }
  return data[len - 1] == xor_of(data, len - 1);
}

}  // namespace tfbus::link
