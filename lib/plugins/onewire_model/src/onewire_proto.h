#pragma once

// 1-Wire protocol facts without hardware (docs/clu-plugins.md 13): the CRC8 of the Maxim/Dallas devices,
// the 64-bit ROM code (family, 48-bit serial, CRC), its text form for the binding target, the serial
// numbers the CLU derives from it, and the ROM and function commands of the bus.
//
// Pure logic: callable from any task (no I/O, no shared state).

#include <cstddef>
#include <cstdint>

namespace onewire_model
{

// ROM commands (Maxim AN937 / DS18B20 data sheet).
constexpr uint8_t kCmdSearchRom = 0xF0;
constexpr uint8_t kCmdMatchRom = 0x55;
constexpr uint8_t kCmdSkipRom = 0xCC;
// Function commands of the DS18B20 / DS18S20 thermometers.
constexpr uint8_t kCmdConvertT = 0x44;
constexpr uint8_t kCmdReadScratchpad = 0xBE;

// Family codes of the supported thermometers (first ROM byte).
constexpr uint8_t kFamilyDs18s20 = 0x10; // DS18S20 / DS1820: 9 bits, half degrees + COUNT_REMAIN
constexpr uint8_t kFamilyDs1822 = 0x22;  // DS1822: the DS18B20 format
constexpr uint8_t kFamilyDs18b20 = 0x28; // DS18B20: 9-12 bits

// Length of the text form of a ROM: 16 lower-case hex digits, bus order (family first, CRC last).
constexpr std::size_t kRomTextLen = 16;

// 64-bit ROM code in bus order: rom[0] family, rom[1..6] serial (least significant byte first),
// rom[7] CRC8 of rom[0..6].
struct Rom
{
  uint8_t b[8] = {};
};

// Thermometer format of a family.
enum class Family : uint8_t
{
  Unsupported = 0, // another device (iButton, EEPROM ...): listed, never read
  Ds18b20,         // DS18B20 and DS1822
  Ds18s20,         // DS18S20 / DS1820
};

// Maxim CRC8 (polynomial x^8 + x^5 + x^4 + 1, reflected 0x8C, initial 0) of `len` bytes.
uint8_t crc8(const uint8_t *data, std::size_t len);

// True when rom[7] is the CRC8 of rom[0..6] and the code is not all zero (an all-zero code has a
// matching CRC but is what a bus without devices reads).
bool rom_valid(const Rom &rom);

// True when both codes are equal.
bool rom_equal(const Rom &a, const Rom &b);

// Thermometer format of the ROM's family.
Family family_of(const Rom &rom);

// API text of a family ("ds18b20", "ds18s20", "other"; docs/api.md).
const char *family_name(Family family);

// Writes the 16-digit text form into `out` (at least kRomTextLen + 1 bytes).
void rom_to_text(const Rom &rom, char *out);

// Parses exactly 16 hex digits (either case) into `out`.  false = wrong length or a non-hex character.
// The CRC is not checked here (rom_valid()).
bool rom_from_text(const char *text, Rom &out);

// Serial number of the sensor's Lua object as the CLU numbers it: the low 32 bits of the 48-bit serial,
// rom[1] least significant (TFBus_2_0_HandleOneWireDiscovery `uaddr`, dump:351654-351760, F-82).
uint32_t clu_sensor_sn(const Rom &rom);

// SensorSerialNumber of the identity report (vector 7): the whole 48-bit serial, rom[1] least significant, unsigned.
// A real CLU shows values above 32 bits in OM (e.g. 7845599869994 = 0x0722b2317c2a, operator screenshots
// 2026-12-03, Z-1004), so the earlier 32-bit sign-extended reading of F-82 was wrong.
uint64_t sensor_serial48(const Rom &rom);

} // namespace onewire_model
