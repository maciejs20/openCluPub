// Candidates of the "Czujniki 1-Wire" table of a hub module, the ROM of an MQTT channel, the check of a
// typed thermometer id and the generated device name.  See hub_sensors.h.

#include "hub_sensors.h"

#include <cstdio>
#include <cstring>

namespace onewire_model
{
namespace
{

// The last part of `text` after the last `sep`, as a pointer into it, with its length in `len`.
const char *last_part(const char *text, char sep, std::size_t &len)
{
  const char *start = std::strrchr(text, sep);
  start = start == nullptr ? text : start + 1;
  len = std::strlen(start);
  return start;
}

// A part of exactly kRomTextLen characters that parses as a thermometer ROM.
bool rom_part(const char *part, std::size_t len, Rom &out)
{
  if (len != kRomTextLen)
  {
    return false;
  }
  char text[kRomTextLen + 1];
  std::memcpy(text, part, kRomTextLen);
  text[kRomTextLen] = '\0';
  Rom rom;
  if (!rom_from_text(text, rom) || !thermometer_rom(rom))
  {
    return false;
  }
  out = rom;
  return true;
}

// True when every character of `text` (`len` of them) is a decimal digit and there is at least one.
bool all_digits(const char *text, std::size_t len)
{
  if (len == 0)
  {
    return false;
  }
  for (std::size_t i = 0; i < len; ++i)
  {
    if (text[i] < '0' || text[i] > '9')
    {
      return false;
    }
  }
  return true;
}

// Index of the candidate with `rom` among the first `n`, or -1.
int find_rom(const Candidate *list, std::size_t n, const Rom &rom)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (list[i].has_rom && rom_equal(list[i].rom, rom))
    {
      return static_cast<int>(i);
    }
  }
  return -1;
}

IdResult sn_result(const char *text, std::size_t len, uint32_t panel_sn, SensorId &out);

// Decides a trimmed text of 16 characters: a ROM, or why not.  Sixteen decimal digits are a hex text too;
// without a valid code they are judged as a number (zero, or too big for 32 bits).
IdResult rom_result(const char *text, std::size_t len, uint32_t panel_sn, SensorId &out)
{
  char buf[kRomTextLen + 1];
  std::memcpy(buf, text, len);
  buf[len] = '\0';
  Rom rom;
  if (!rom_from_text(buf, rom))
  {
    return IdResult::Format;
  }
  if (!rom_valid(rom))
  {
    return all_digits(text, len) ? sn_result(text, len, panel_sn, out) : IdResult::Crc;
  }
  if (family_of(rom) == Family::Unsupported)
  {
    return IdResult::Family;
  }
  out.has_rom = true;
  out.rom = rom;
  out.sn = clu_sensor_sn(rom);
  return IdResult::Rom;
}

// Decides a trimmed text of digits only (other than 16 characters): an SN, or why not.
IdResult sn_result(const char *text, std::size_t len, uint32_t panel_sn, SensorId &out)
{
  if (!all_digits(text, len))
  {
    return IdResult::Format;
  }
  // More than ten digits (leading zeros aside) cannot fit 32 bits.
  uint64_t value = 0;
  for (std::size_t i = 0; i < len; ++i)
  {
    value = value * 10u + static_cast<uint64_t>(text[i] - '0');
    if (value > 0xffffffffull)
    {
      return IdResult::SnRange;
    }
  }
  if (value == 0)
  {
    return IdResult::SnZero;
  }
  if (value == panel_sn)
  {
    return IdResult::SnPanel;
  }
  out.sn = static_cast<uint32_t>(value);
  return IdResult::Sn;
}

} // namespace

// A valid code of a family the plugin reads.
bool thermometer_rom(const Rom &rom)
{
  return rom_valid(rom) && family_of(rom) != Family::Unsupported;
}

// The topic first (the usual place, e.g. "/kc868/temps/<rom>"), then the field path.
bool rom_in_channel(const char *topic, const char *field, Rom &out)
{
  std::size_t len = 0;
  if (topic != nullptr && topic[0] != '\0')
  {
    const char *part = last_part(topic, '/', len);
    if (rom_part(part, len, out))
    {
      return true;
    }
  }
  if (field != nullptr && field[0] != '\0')
  {
    const char *part = last_part(field, '.', len);
    if (rom_part(part, len, out))
    {
      return true;
    }
  }
  return false;
}

// Trims the spaces, then 16 characters are a ROM, anything else an SN.
IdResult parse_sensor_id(const char *text, uint32_t panel_sn, SensorId &out)
{
  out = SensorId{};
  if (text == nullptr)
  {
    return IdResult::Empty;
  }
  while (*text == ' ')
  {
    ++text;
  }
  std::size_t len = std::strlen(text);
  while (len > 0 && text[len - 1] == ' ')
  {
    --len;
  }
  if (len == 0)
  {
    return IdResult::Empty;
  }
  return len == kRomTextLen ? rom_result(text, len, panel_sn, out) : sn_result(text, len, panel_sn, out);
}

// The two accepted results.
bool id_ok(IdResult r)
{
  return r == IdResult::Rom || r == IdResult::Sn;
}

// Fixed texts by value.
const char *id_result_name(IdResult r)
{
  switch (r)
  {
  case IdResult::Rom: return "rom";
  case IdResult::Sn: return "sn";
  case IdResult::Empty: return "empty";
  case IdResult::Format: return "format";
  case IdResult::Crc: return "crc";
  case IdResult::Family: return "family";
  case IdResult::SnZero: return "sn_zero";
  case IdResult::SnRange: return "sn_range";
  case IdResult::SnPanel: return "sn_panel";
  }
  return "format";
}

// Polish texts of the refusals (shown under the input of the table).
const char *id_result_text(IdResult r)
{
  switch (r)
  {
  case IdResult::Rom:
  case IdResult::Sn: return nullptr;
  case IdResult::Empty: return "wpisz ROM termometru (16 znaków szesnastkowych) albo jego numer seryjny";
  case IdResult::Format: return "to nie jest ROM (16 znaków szesnastkowych) ani numer seryjny (same cyfry)";
  case IdResult::Crc: return "ROM ma złą sumę kontrolną (CRC) – sprawdź, czy nie ma literówki";
  case IdResult::Family: return "ten ROM nie jest termometrem DS18B20, DS18S20 ani DS1822";
  case IdResult::SnZero: return "numer seryjny nie może być 0";
  case IdResult::SnRange: return "numer seryjny musi być z zakresu 1…4294967295";
  case IdResult::SnPanel: return "to numer seryjny tego sterownika (CLU)";
  }
  return "to nie jest ROM (16 znaków szesnastkowych) ani numer seryjny (same cyfry)";
}

// "1W " and the ROM text, or the decimal SN.
void sensor_name(const Rom *rom, uint32_t sn, char *out, std::size_t cap)
{
  if (cap == 0)
  {
    return;
  }
  if (rom != nullptr)
  {
    char text[kRomTextLen + 1];
    rom_to_text(*rom, text);
    std::snprintf(out, cap, "%s%s", kSensorNamePrefix, text);
    return;
  }
  std::snprintf(out, cap, "%s%lu", kSensorNamePrefix, static_cast<unsigned long>(sn));
}

// Bus thermometers first, then the MQTT channels joined by ROM or on their own.
std::size_t build_candidates(const Rom *bus, std::size_t bus_n, const MqttSource *mqtt, std::size_t mqtt_n,
                             Candidate *out, std::size_t cap)
{
  std::size_t n = 0;
  for (std::size_t i = 0; bus != nullptr && i < bus_n && i < kNoSource && n < cap; ++i)
  {
    if (!thermometer_rom(bus[i]) || find_rom(out, n, bus[i]) >= 0)
    {
      continue;
    }
    Candidate &c = out[n++];
    c = Candidate{};
    c.has_rom = true;
    c.rom = bus[i];
    c.sn = clu_sensor_sn(bus[i]);
    c.bus = static_cast<uint8_t>(i);
  }
  for (std::size_t j = 0; mqtt != nullptr && j < mqtt_n && j < kNoSource; ++j)
  {
    const MqttSource &m = mqtt[j];
    const int at = m.has_rom ? find_rom(out, n, m.rom) : -1;
    if (at >= 0 && out[at].mqtt == kNoSource)
    {
      out[at].mqtt = static_cast<uint8_t>(j);
      continue;
    }
    if (n >= cap)
    {
      break;
    }
    Candidate &c = out[n++];
    c = Candidate{};
    c.has_rom = m.has_rom;
    c.rom = m.rom;
    c.sn = m.has_rom ? clu_sensor_sn(m.rom) : 0;
    c.mqtt = static_cast<uint8_t>(j);
    c.duplicate = at >= 0;
  }
  return n;
}

} // namespace onewire_model
