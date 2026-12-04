// 1-Wire protocol facts: CRC8, ROM code checks, text form and the serial numbers of the CLU.  See
// onewire_proto.h.

#include "onewire_proto.h"
#include "text_blank.h"

namespace onewire_model
{
namespace
{

} // namespace

// Bitwise, LSB first: the bus sends every byte least significant bit first.
uint8_t crc8(const uint8_t *data, std::size_t len)
{
  uint8_t crc = 0;
  for (std::size_t i = 0; i < len; ++i)
  {
    uint8_t byte = data[i];
    for (int bit = 0; bit < 8; ++bit)
    {
      const bool mix = ((crc ^ byte) & 1u) != 0;
      crc = static_cast<uint8_t>(crc >> 1);
      if (mix)
      {
        crc = static_cast<uint8_t>(crc ^ 0x8Cu);
      }
      byte = static_cast<uint8_t>(byte >> 1);
    }
  }
  return crc;
}

// CRC of the first seven bytes against the eighth; all zero is rejected separately.
bool rom_valid(const Rom &rom)
{
  bool any = false;
  for (uint8_t v : rom.b)
  {
    any = any || v != 0;
  }
  return any && crc8(rom.b, 7) == rom.b[7];
}

// Byte by byte.
bool rom_equal(const Rom &a, const Rom &b)
{
  for (int i = 0; i < 8; ++i)
  {
    if (a.b[i] != b.b[i])
    {
      return false;
    }
  }
  return true;
}

// DS1822 has the DS18B20 scratchpad format.
Family family_of(const Rom &rom)
{
  switch (rom.b[0])
  {
  case kFamilyDs18b20:
  case kFamilyDs1822:
    return Family::Ds18b20;
  case kFamilyDs18s20:
    return Family::Ds18s20;
  default:
    return Family::Unsupported;
  }
}

// Names of docs/api.md.
const char *family_name(Family family)
{
  switch (family)
  {
  case Family::Ds18b20: return "ds18b20";
  case Family::Ds18s20: return "ds18s20";
  case Family::Unsupported: break;
  }
  return "other";
}

// Two lower-case digits per byte, bus order.
void rom_to_text(const Rom &rom, char *out)
{
  static constexpr char kDigits[] = "0123456789abcdef";
  for (int i = 0; i < 8; ++i)
  {
    out[i * 2] = kDigits[rom.b[i] >> 4];
    out[i * 2 + 1] = kDigits[rom.b[i] & 0x0F];
  }
  out[kRomTextLen] = '\0';
}

// Exactly kRomTextLen digits, nothing after them.
bool rom_from_text(const char *text, Rom &out)
{
  if (text == nullptr)
  {
    return false;
  }
  for (std::size_t i = 0; i < kRomTextLen; i += 2)
  {
    const int hi = core_text::hex_value(text[i]);
    const int lo = hi < 0 ? -1 : core_text::hex_value(text[i + 1]);
    if (lo < 0)
    {
      return false;
    }
    out.b[i / 2] = static_cast<uint8_t>((hi << 4) | lo);
  }
  return text[kRomTextLen] == '\0';
}

// rom[1..6] is serial[0..5], serial[0] least significant (contract in the header).
uint64_t sensor_serial48(const Rom &rom)
{
  uint64_t v = 0;
  for (int i = 6; i >= 1; --i)
  {
    v = (v << 8) | rom.b[i];
  }
  return v;
}

// rom[1] is serial[0].
uint32_t clu_sensor_sn(const Rom &rom)
{
  return static_cast<uint32_t>(rom.b[1]) | (static_cast<uint32_t>(rom.b[2]) << 8) |
         (static_cast<uint32_t>(rom.b[3]) << 16) | (static_cast<uint32_t>(rom.b[4]) << 24);
}

} // namespace onewire_model
