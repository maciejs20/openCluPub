// 1-Wire slot timing as RMT symbols: encoding of the transmitted slots and decoding of the loop-back.
// See slot_timing.h.

#include "slot_timing.h"

namespace onewire_model
{

// Low for the reset pulse, then released.
Symbol reset_symbol()
{
  return Symbol{kResetLowUs, 0, kResetReleaseUs, 1};
}

// Short low for a 1, long low for a 0; the slot is 70 us either way.
Symbol bit_symbol(bool one)
{
  return one ? Symbol{kWrite1LowUs, 0, kWrite1HighUs, 1} : Symbol{kWrite0LowUs, 0, kWrite0HighUs, 1};
}

// LSB first.
void byte_symbols(uint8_t value, Symbol (&out)[8])
{
  for (int i = 0; i < 8; ++i)
  {
    out[i] = bit_symbol(((value >> i) & 1u) != 0);
  }
}

// The first symbol is the master's own reset low (loop-back); the presence low follows the release.
bool decode_presence(const Symbol *rx, std::size_t count)
{
  if (rx == nullptr || count < 2)
  {
    return false;
  }
  return rx[0].level0 == 0 && rx[0].level1 == 1 && rx[0].dur1 >= kPresenceWaitMinUs && rx[1].level0 == 0 &&
         rx[1].dur0 >= kPresenceMinUs;
}

// One symbol per slot: its low part is the master's start pulse, stretched by a device sending 0.
bool decode_bits(const Symbol *rx, std::size_t count, uint8_t bits, uint8_t &out)
{
  if (rx == nullptr || bits > 8 || count < bits)
  {
    return false;
  }
  uint8_t v = 0;
  for (uint8_t i = 0; i < bits; ++i)
  {
    if (rx[i].level0 != 0)
    {
      return false;
    }
    if (rx[i].dur0 < kReadSampleUs)
    {
      v = static_cast<uint8_t>(v | (1u << i));
    }
  }
  out = v;
  return true;
}

} // namespace onewire_model
