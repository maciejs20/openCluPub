// DS18B20 / DS18S20 scratchpad parsing and temperature conversion.  See ds18x20.h.

#include "ds18x20.h"

namespace onewire_model
{
namespace
{

// True when every byte equals `v`.
bool all_bytes(const uint8_t (&sp)[kScratchpadLen], uint8_t v)
{
  for (uint8_t b : sp)
  {
    if (b != v)
    {
      return false;
    }
  }
  return true;
}

// DS18B20 register: signed 1/16 °C; resolution from configuration bits R1:R0 (byte 4 bits 6:5).
Reading ds18b20(const uint8_t (&sp)[kScratchpadLen])
{
  Reading r;
  r.bits = static_cast<uint8_t>(9 + ((sp[4] >> 5) & 0x03));
  int32_t raw = static_cast<int16_t>(static_cast<uint16_t>(sp[0] | (sp[1] << 8)));
  // Bits below the resolution are undefined in the register (data sheet): 9 bits keep 1/2 °C steps.
  const int32_t step = 1 << (12 - r.bits);
  raw -= ((raw % step) + step) % step;
  r.sixteenths = raw;
  return r;
}

// DS18S20 register: signed 1/2 °C, extended with COUNT_REMAIN (byte 6) and COUNT_PER_C (byte 7).
Reading ds18s20(const uint8_t (&sp)[kScratchpadLen])
{
  Reading r;
  const int32_t raw = static_cast<int16_t>(static_cast<uint16_t>(sp[0] | (sp[1] << 8)));
  const int32_t count_remain = sp[6];
  const int32_t count_per_c = sp[7];
  if (count_per_c != 16 || count_remain > count_per_c)
  {
    r.bits = 9;
    r.sixteenths = raw * 8;
    return r;
  }
  // TEMP_READ = register without the 0.5 bit (arithmetic shift keeps the sign); -0.25 °C = -4/16.
  const int32_t temp_read = raw >> 1;
  r.bits = 12;
  r.sixteenths = temp_read * 16 - 4 + (count_per_c - count_remain);
  return r;
}

} // namespace

// Response checks first (all FF, all 0, CRC), then the family's format.
ReadError parse_scratchpad(Family family, const uint8_t (&sp)[kScratchpadLen], Reading &out)
{
  if (all_bytes(sp, 0xFF))
  {
    return ReadError::NoResponse;
  }
  if (all_bytes(sp, 0x00))
  {
    return ReadError::AllZero;
  }
  if (crc8(sp, 8) != sp[8])
  {
    return ReadError::Crc;
  }
  switch (family)
  {
  case Family::Ds18b20:
    out = ds18b20(sp);
    return ReadError::Ok;
  case Family::Ds18s20:
    out = ds18s20(sp);
    return ReadError::Ok;
  case Family::Unsupported:
    break;
  }
  return ReadError::Unsupported;
}

// x * 10 / 16 with the remainder rounded half away from zero.
int16_t to_tenths(int32_t sixteenths)
{
  const int32_t scaled = sixteenths * 10;
  const int32_t q = scaled >= 0 ? (scaled + 8) / 16 : -((-scaled + 8) / 16);
  return static_cast<int16_t>(q);
}

// raw * 6 + raw / 4 with the truncating division of the hub's MCU.
int32_t hub_hundredths(int32_t sixteenths)
{
  return sixteenths * 6 + sixteenths / 4;
}

// tCONV maxima of the data sheet.
uint32_t conversion_ms(uint8_t bits)
{
  switch (bits)
  {
  case 9: return 94;
  case 10: return 188;
  case 11: return 375;
  default: return kConversionMaxMs;
  }
}

// Names of docs/api.md.
const char *read_error_name(ReadError e)
{
  switch (e)
  {
  case ReadError::Ok: return "ok";
  case ReadError::NoResponse: return "no_response";
  case ReadError::AllZero: return "all_zero";
  case ReadError::Crc: return "crc";
  case ReadError::Unsupported: return "unsupported";
  }
  return "crc";
}

} // namespace onewire_model
